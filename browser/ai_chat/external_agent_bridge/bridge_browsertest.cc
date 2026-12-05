// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/weak_ptr.h"
#include "base/posix/eintr_wrapper.h"
#include "base/process/process_handle.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "brave/browser/ai_chat/ai_chat_agent_profile_helper.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_consent.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_prefs.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_server.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_service.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_service_factory.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/components/ai_chat/core/browser/utils.h"
#include "brave/components/ai_chat/core/common/features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/actor/core/task_id.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ai_chat::external_agent_bridge {
namespace {

// Answers consent prompts as the test says; no dialog is shown.
class FakePrompter : public BridgeConsentPrompter {
 public:
  enum class Mode { kAllow, kDeny, kHold };

  struct Prompt_ {
    std::string client;
    std::string origin;
    std::string task;
  };

  base::OnceClosure Prompt(Profile*,
                           std::string client_name,
                           std::string origin,
                           std::string task_name,
                           Callback callback) override {
    prompts.push_back({client_name, origin, task_name});
    if (mode == Mode::kHold) {
      held_ = std::move(callback);
    } else {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback), mode == Mode::kAllow));
    }
    return base::BindOnce(&FakePrompter::Cancel, weak_factory_.GetWeakPtr());
  }

  void Cancel() {
    ++cancel_count;
    held_.Reset();
  }

  Mode mode = Mode::kAllow;
  std::vector<Prompt_> prompts;
  int cancel_count = 0;

 private:
  Callback held_;
  base::WeakPtrFactory<FakePrompter> weak_factory_{this};
};

struct Reply {
  std::vector<std::string> lines;
  bool closed = false;
};

// Talks to the bridge over a real Unix socket, off the UI thread so the
// browser can answer (consent, registry work) while it waits.
Reply RunClient(base::FilePath socket_path,
                std::vector<std::string> to_send,
                size_t expected_lines,
                bool wait_for_close) {
  Reply reply;
  const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) {
    return reply;
  }
  sockaddr_un address = {};
  address.sun_family = AF_UNIX;
  const std::string& path = socket_path.value();
  base::span<char> path_buffer(address.sun_path);
  CHECK_LT(path.size(), path_buffer.size());
  path_buffer.first(path.size()).copy_from(base::span(path));
  if (connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) !=
      0) {
    close(fd);
    return reply;
  }
  for (const std::string& data : to_send) {
    if (!base::WriteFileDescriptor(fd, base::as_byte_span(data))) {
      break;
    }
  }
  std::string pending;
  char buffer[4096];
  const base::TimeTicks deadline = base::TimeTicks::Now() + base::Seconds(15);
  while (base::TimeTicks::Now() < deadline) {
    const bool want_more = reply.lines.size() < expected_lines;
    if (!want_more && !wait_for_close) {
      break;
    }
    pollfd poll_fd = {fd, POLLIN, 0};
    if (poll(&poll_fd, 1, 500) <= 0) {
      continue;
    }
    const ssize_t count = HANDLE_EINTR(read(fd, buffer, sizeof(buffer)));
    if (count <= 0) {
      reply.closed = true;
      break;
    }
    pending.append(buffer, static_cast<size_t>(count));
    size_t newline;
    while ((newline = pending.find('\n')) != std::string::npos) {
      reply.lines.push_back(pending.substr(0, newline));
      pending.erase(0, newline + 1);
    }
  }
  close(fd);
  return reply;
}

std::string Line(int id, const std::string& method, base::DictValue params) {
  base::DictValue request;
  request.Set("id", id);
  request.Set("method", method);
  request.Set("params", std::move(params));
  return base::WriteJson(request).value_or(std::string()) + "\n";
}

base::DictValue Parse(const std::string& line) {
  std::optional<base::DictValue> parsed =
      base::JSONReader::ReadDict(line, base::JSON_PARSE_RFC);
  return parsed ? std::move(*parsed) : base::DictValue();
}

std::string ErrorCodeOf(const std::string& line) {
  base::DictValue response = Parse(line);
  const base::DictValue* error = response.FindDict("error");
  const std::string* code = error ? error->FindString("code") : nullptr;
  return code ? *code : std::string();
}

const base::DictValue* ResultOf(const base::DictValue& response) {
  return response.FindDict("result");
}

class BridgeBrowserTest : public InProcessBrowserTest {
 public:
  BridgeBrowserTest() {
    feature_list_.InitWithFeatures({features::kAIChatAgentProfile}, {});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // The test harness's temp dir is too long for a sockaddr_un path.
    ASSERT_TRUE(
        socket_dir_.CreateUniqueTempDirUnderPath(base::FilePath("/tmp")));
    ASSERT_TRUE(profile_dir_.CreateUniqueTempDir());
    ASSERT_TRUE(home_dir_.CreateUniqueTempDir());
    ai_chat::SetUserOptedIn(browser()->GetProfile()->GetPrefs(), true);
    base::test::TestFuture<BrowserWindowInterface*> future;
    OpenBrowserWindowForAIChatAgentProfileForTesting(*browser()->GetProfile(),
                                                     future.GetCallback());
    BrowserWindowInterface* agent_window = future.Take();
    ASSERT_TRUE(agent_window);
    agent_profile_ = agent_window->GetProfile();
    registry_ = ExternalAgentTaskRegistryFactory::GetForProfile(agent_profile_);
    ASSERT_TRUE(registry_);
    prompter_override_.emplace(&prompter_);
  }

  void TearDownOnMainThread() override {
    if (agent_profile_) {
      agent_profile_->GetPrefs()->SetBoolean(prefs::kEnabled, false);
    }
    prompter_override_.reset();
    options_override_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  BridgeOptions TestOptions() {
    BridgeOptions options;
    options.socket_dir = socket_dir_.GetPath().AppendASCII("s");
    options.profile_discovery_dir = profile_dir_.GetPath().AppendASCII("p");
    options.home_discovery_dir = home_dir_.GetPath().AppendASCII("h");
    options.session_grace = grace_;
    options.consent_timeout = consent_timeout_;
    return options;
  }

  // Turns the bridge on through the pref, as a user would, and waits until it
  // serves.
  void StartBridge() {
    options_ = TestOptions();
    options_override_.emplace(options_);
    agent_profile_->GetPrefs()->SetBoolean(prefs::kEnabled, true);
    BridgeService* service =
        BridgeServiceFactory::GetForProfile(agent_profile_);
    ASSERT_TRUE(service);
    base::test::TestFuture<bool> started;
    service->RunWhenStartedForTesting(started.GetCallback());
    ASSERT_TRUE(started.Get());
    endpoint_ = service->server_for_testing()->endpoint_for_testing();
  }

  Reply Talk(std::vector<std::string> lines,
             size_t expected,
             bool wait_for_close = false) {
    base::test::TestFuture<Reply> future;
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(&RunClient, endpoint_.socket_path, std::move(lines),
                       expected, wait_for_close),
        future.GetCallback());
    return future.Take();
  }

  std::string HelloLine(int id,
                        const std::string& client = "test-client",
                        const std::string& session = std::string(),
                        const std::string& secret = std::string()) {
    base::DictValue params;
    base::ListValue protocols;
    protocols.Append(1);
    params.Set("protocol", std::move(protocols));
    params.Set("client", client);
    params.Set("secret", secret.empty() ? endpoint_.secret : secret);
    if (!session.empty()) {
      params.Set("session", session);
    }
    return Line(id, "hello", std::move(params));
  }

  static std::string CreateLine(
      int id,
      const std::string& name = "Compare prices",
      const std::string& origin = "https://example.test") {
    base::DictValue params;
    params.Set("name", name);
    params.Set("origin", origin);
    return Line(id, "space.create", std::move(params));
  }

  static std::string TaskLine(int id, const std::string& method, int task_id) {
    base::DictValue params;
    params.Set("task_id", task_id);
    return Line(id, method, std::move(params));
  }

  // hello + space.create in one connection; returns {session, task_id}.
  std::pair<std::string, int> StartTask(
      const std::string& client = "test-client") {
    Reply reply = Talk({HelloLine(1, client), CreateLine(2)}, 2);
    EXPECT_EQ(reply.lines.size(), 2u);
    if (reply.lines.size() < 2) {
      return {std::string(), 0};
    }
    base::DictValue hello = Parse(reply.lines[0]);
    base::DictValue created = Parse(reply.lines[1]);
    const std::string* session = ResultOf(hello)->FindString("session");
    const std::optional<int> task_id = ResultOf(created)->FindInt("task_id");
    EXPECT_TRUE(session && task_id);
    return {session ? *session : std::string(), task_id.value_or(0)};
  }

  bool SpaceExists(int task_id) {
    for (const auto& space : registry_->GetSpaces()) {
      if (space.id.value() == task_id) {
        return true;
      }
    }
    return false;
  }

  ExternalAgentTaskRegistry* registry() { return registry_; }
  FakePrompter& prompter() { return prompter_; }
  Profile* agent_profile() { return agent_profile_; }
  const BridgeServer::Endpoint& endpoint() const { return endpoint_; }
  const BridgeOptions& options() const { return options_; }
  BridgeServer* server() {
    return BridgeServiceFactory::GetForProfile(agent_profile_)
        ->server_for_testing();
  }

  base::TimeDelta grace_ = base::Seconds(120);
  base::TimeDelta consent_timeout_ = base::Seconds(60);

 private:
  base::test::ScopedFeatureList feature_list_;
  base::ScopedTempDir socket_dir_;
  base::ScopedTempDir profile_dir_;
  base::ScopedTempDir home_dir_;
  FakePrompter prompter_;
  std::optional<ScopedConsentPrompterForTesting> prompter_override_;
  std::optional<ScopedBridgeOptionsForTesting> options_override_;
  raw_ptr<Profile> agent_profile_ = nullptr;
  raw_ptr<ExternalAgentTaskRegistry> registry_ = nullptr;
  BridgeOptions options_;
  BridgeServer::Endpoint endpoint_;
};

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, OffUntilEnabledThenFollowsThePref) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  BridgeService* service = BridgeServiceFactory::GetForProfile(agent_profile());
  ASSERT_TRUE(service);
  EXPECT_FALSE(service->server_for_testing())
      << "The bridge must be off by default.";

  StartBridge();
  const base::FilePath socket = endpoint().socket_path;
  EXPECT_TRUE(base::PathExists(socket));
  agent_profile()->GetPrefs()->SetBoolean(prefs::kEnabled, false);
  EXPECT_FALSE(service->server_for_testing());
  EXPECT_TRUE(base::test::RunUntil([&] { return !base::PathExists(socket); }));
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, EndpointFilesArePrivate) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  StartBridge();
  // Directories 0700; files and the socket 0600.
  auto mode_of = [](const base::FilePath& path) {
    int mode = 0;
    EXPECT_TRUE(base::GetPosixFilePermissions(path, &mode)) << path;
    return mode & 0777;
  };
  const base::FilePath endpoint_json =
      options().profile_discovery_dir.AppendASCII("endpoint.json");
  const base::FilePath bridge_json =
      options().home_discovery_dir.AppendASCII("bridge.json");
  EXPECT_EQ(mode_of(endpoint().socket_path), 0600);
  EXPECT_EQ(mode_of(options().socket_dir), 0700);
  EXPECT_EQ(mode_of(endpoint_json), 0600);
  EXPECT_EQ(mode_of(options().profile_discovery_dir), 0700);
  EXPECT_EQ(mode_of(bridge_json), 0600);
  EXPECT_EQ(mode_of(options().home_discovery_dir), 0700);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(bridge_json, &contents));
  base::DictValue discovery = Parse(contents);
  ASSERT_TRUE(discovery.FindString("secret"));
  EXPECT_EQ(*discovery.FindString("secret"), endpoint().secret);
  EXPECT_EQ(*discovery.FindString("socket"), endpoint().socket_path.value());
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, WrongSecretIsRejectedAndClosed) {
  StartBridge();
  Reply reply = Talk({HelloLine(1, "test-client", "", std::string(64, 'a'))}, 1,
                     /*wait_for_close=*/true);
  ASSERT_EQ(reply.lines.size(), 1u);
  EXPECT_EQ(ErrorCodeOf(reply.lines[0]), "unauthorized");
  EXPECT_TRUE(reply.closed);
  EXPECT_EQ(server()->session_count_for_testing(), 0u);
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, RequestBeforeHelloIsRejected) {
  StartBridge();
  Reply reply = Talk({TaskLine(1, "space.status", 1)}, 1,
                     /*wait_for_close=*/true);
  ASSERT_EQ(reply.lines.size(), 1u);
  EXPECT_EQ(ErrorCodeOf(reply.lines[0]), "unauthorized");
  EXPECT_TRUE(reply.closed);
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, MalformedAndOversizeInputIsRejected) {
  StartBridge();
  Reply malformed = Talk({"this is not json\n"}, 1, /*wait_for_close=*/true);
  ASSERT_EQ(malformed.lines.size(), 1u);
  EXPECT_EQ(ErrorCodeOf(malformed.lines[0]), "bad_request");
  EXPECT_TRUE(malformed.closed);

  Reply oversize = Talk({std::string(kMaxLineLength + 100, 'x')}, 1,
                        /*wait_for_close=*/true);
  ASSERT_EQ(oversize.lines.size(), 1u);
  EXPECT_EQ(ErrorCodeOf(oversize.lines[0]), "bad_request");
  EXPECT_TRUE(oversize.closed);

  Reply version = Talk({[&] {
                         base::DictValue params;
                         base::ListValue protocols;
                         protocols.Append(2);
                         params.Set("protocol", std::move(protocols));
                         params.Set("client", "test-client");
                         params.Set("secret", endpoint().secret);
                         return Line(1, "hello", std::move(params));
                       }()},
                       1, /*wait_for_close=*/true);
  ASSERT_EQ(version.lines.size(), 1u);
  EXPECT_EQ(ErrorCodeOf(version.lines[0]), "unsupported_protocol");
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, ConsentDeniedCreatesNothing) {
  StartBridge();
  prompter().mode = FakePrompter::Mode::kDeny;
  Reply reply = Talk({HelloLine(1), CreateLine(2)}, 2);
  ASSERT_EQ(reply.lines.size(), 2u);
  EXPECT_EQ(ErrorCodeOf(reply.lines[1]), "consent_denied");
  EXPECT_TRUE(registry()->GetSpaces().empty());
  ASSERT_EQ(prompter().prompts.size(), 1u);
  EXPECT_EQ(prompter().prompts[0].client, "test-client");
  EXPECT_EQ(prompter().prompts[0].origin, "https://example.test");
  EXPECT_EQ(prompter().prompts[0].task, "Compare prices");
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, ConsentTimeoutDismissesThePrompt) {
  consent_timeout_ = base::Milliseconds(300);
  StartBridge();
  prompter().mode = FakePrompter::Mode::kHold;
  Reply reply = Talk({HelloLine(1), CreateLine(2)}, 2);
  ASSERT_EQ(reply.lines.size(), 2u);
  EXPECT_EQ(ErrorCodeOf(reply.lines[1]), "consent_timeout");
  EXPECT_EQ(prompter().cancel_count, 1);
  EXPECT_TRUE(registry()->GetSpaces().empty());
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, DroppedConnectionDismissesThePrompt) {
  StartBridge();
  prompter().mode = FakePrompter::Mode::kHold;
  // The client sends the request and leaves without waiting for the answer.
  Talk({HelloLine(1), CreateLine(2)}, 1);
  EXPECT_TRUE(
      base::test::RunUntil([&] { return prompter().cancel_count == 1; }));
  EXPECT_TRUE(registry()->GetSpaces().empty());
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, TaskLifecycleHappyPath) {
  StartBridge();
  auto [session, task_id] = StartTask();
  ASSERT_NE(task_id, 0);
  ASSERT_EQ(registry()->GetSpaces().size(), 1u);
  EXPECT_EQ(registry()->GetSpaces()[0].name, u"Compare prices");

  base::DictValue action;
  action.Set("task_id", task_id);
  action.Set("summary", "Filling the date");
  Reply reply = Talk({HelloLine(1, "test-client", session),
                      TaskLine(2, "space.createTab", task_id),
                      Line(3, "space.setAction", std::move(action)),
                      TaskLine(4, "space.status", task_id)},
                     4);
  ASSERT_EQ(reply.lines.size(), 4u);
  base::DictValue tab = Parse(reply.lines[1]);
  ASSERT_TRUE(ResultOf(tab));
  const std::optional<int> tab_id = ResultOf(tab)->FindInt("tab_id");
  ASSERT_TRUE(tab_id);
  base::DictValue status = Parse(reply.lines[3]);
  ASSERT_TRUE(ResultOf(status));
  EXPECT_EQ(*ResultOf(status)->FindString("state"), "agent");
  EXPECT_EQ(*ResultOf(status)->FindString("action"), "Filling the date");
  const base::ListValue* tabs = ResultOf(status)->FindList("tabs");
  ASSERT_TRUE(tabs);
  ASSERT_EQ(tabs->size(), 1u);
  EXPECT_EQ((*tabs)[0].GetInt(), *tab_id);

  // The tab is about:blank, which is not the origin the user granted.
  base::DictValue observe;
  observe.Set("task_id", task_id);
  observe.Set("tab_id", *tab_id);
  Reply observed = Talk({HelloLine(1, "test-client", session),
                         Line(2, "space.observe", std::move(observe))},
                        2);
  ASSERT_EQ(observed.lines.size(), 2u);
  EXPECT_EQ(ErrorCodeOf(observed.lines[1]), "not_permitted");

  Reply finished = Talk({HelloLine(1, "test-client", session),
                         TaskLine(2, "space.finish", task_id),
                         TaskLine(3, "space.status", task_id)},
                        3);
  ASSERT_EQ(finished.lines.size(), 3u);
  EXPECT_TRUE(ResultOf(Parse(finished.lines[1])));
  EXPECT_EQ(ErrorCodeOf(finished.lines[2]), "not_found");
  EXPECT_FALSE(SpaceExists(task_id));
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, SessionsCannotSeeEachOthersTasks) {
  StartBridge();
  auto [session_a, task_a] = StartTask("client-a");
  ASSERT_NE(task_a, 0);
  Reply other =
      Talk({HelloLine(1, "client-b"), TaskLine(2, "space.status", task_a),
            TaskLine(3, "space.createTab", task_a),
            TaskLine(4, "space.finish", task_a)},
           4);
  ASSERT_EQ(other.lines.size(), 4u);
  EXPECT_EQ(ErrorCodeOf(other.lines[1]), "not_found");
  EXPECT_EQ(ErrorCodeOf(other.lines[2]), "not_found");
  EXPECT_EQ(ErrorCodeOf(other.lines[3]), "not_found");
  EXPECT_TRUE(SpaceExists(task_a));
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, UserTakeoverBlocksTheClient) {
  StartBridge();
  auto [session, task_id] = StartTask();
  ASSERT_NE(task_id, 0);
  ASSERT_TRUE(registry()->PauseForUser(actor::TaskId(task_id)));
  Reply reply = Talk({HelloLine(1, "test-client", session),
                      TaskLine(2, "space.createTab", task_id),
                      TaskLine(3, "space.status", task_id)},
                     3);
  ASSERT_EQ(reply.lines.size(), 3u);
  EXPECT_EQ(ErrorCodeOf(reply.lines[1]), "not_permitted");
  EXPECT_EQ(*ResultOf(Parse(reply.lines[2]))->FindString("state"), "user");
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, SessionResumesAfterDisconnect) {
  StartBridge();
  auto [session, task_id] = StartTask();
  ASSERT_NE(task_id, 0);
  // A second client cannot take the session over under another name, nor
  // with a made-up id.
  Reply wrong_name = Talk({HelloLine(1, "someone-else", session)}, 1,
                          /*wait_for_close=*/true);
  ASSERT_EQ(wrong_name.lines.size(), 1u);
  EXPECT_EQ(ErrorCodeOf(wrong_name.lines[0]), "bad_request");
  Reply unknown = Talk({HelloLine(1, "test-client", std::string(32, 'a'))}, 1);
  ASSERT_EQ(unknown.lines.size(), 1u);
  EXPECT_EQ(ErrorCodeOf(unknown.lines[0]), "session_not_found");

  Reply resumed = Talk({HelloLine(1, "test-client", session),
                        TaskLine(2, "space.status", task_id)},
                       2);
  ASSERT_EQ(resumed.lines.size(), 2u);
  base::DictValue hello = Parse(resumed.lines[0]);
  EXPECT_TRUE(*ResultOf(hello)->FindBool("resumed"));
  EXPECT_EQ(*ResultOf(hello)->FindString("session"), session);
  EXPECT_EQ(*ResultOf(Parse(resumed.lines[1]))->FindString("state"), "agent");
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, GraceExpiryStopsTheTasks) {
  grace_ = base::Milliseconds(300);
  StartBridge();
  auto [session, task_id] = StartTask();
  ASSERT_NE(task_id, 0);
  ASSERT_TRUE(SpaceExists(task_id));
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return server()->session_count_for_testing() == 0u; }));
  EXPECT_FALSE(SpaceExists(task_id));
  Reply late = Talk({HelloLine(1, "test-client", session)}, 1);
  ASSERT_EQ(late.lines.size(), 1u);
  EXPECT_EQ(ErrorCodeOf(late.lines[0]), "session_not_found");
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest,
                       TasksTheUserStoppedDoNotCountAgainstTheLimit) {
  StartBridge();
  std::vector<std::string> lines = {HelloLine(1)};
  for (int i = 0; i < 9; ++i) {
    lines.push_back(CreateLine(2 + i));
  }
  Reply reply = Talk(lines, 10);
  ASSERT_EQ(reply.lines.size(), 10u);
  std::optional<int> first_task =
      ResultOf(Parse(reply.lines[1]))->FindInt("task_id");
  ASSERT_TRUE(first_task);
  EXPECT_EQ(ErrorCodeOf(reply.lines[9]), "limit_exceeded");

  ASSERT_TRUE(registry()->StopForUser(actor::TaskId(*first_task)));
  const std::string session =
      *ResultOf(Parse(reply.lines[0]))->FindString("session");
  Reply again = Talk({HelloLine(1, "test-client", session), CreateLine(2)}, 2);
  ASSERT_EQ(again.lines.size(), 2u);
  EXPECT_TRUE(ResultOf(Parse(again.lines[1])))
      << "A stopped task must free its slot.";
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, StartupSweepsOnlyDeadSockets) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  const base::FilePath dir = TestOptions().socket_dir;
  ASSERT_TRUE(base::CreateDirectory(dir));
  ASSERT_TRUE(base::SetPosixFilePermissions(dir, 0700));
  // macOS and Linux never hand out a pid this large.
  const base::FilePath dead = dir.AppendASCII("bridge-9999999-dead.sock");
  const base::FilePath alive = dir.AppendASCII(
      "bridge-" + base::NumberToString(base::GetCurrentProcId()) +
      "-other.sock");
  const base::FilePath unrelated = dir.AppendASCII("notes.txt");
  for (const base::FilePath& file : {dead, alive, unrelated}) {
    ASSERT_TRUE(base::WriteFile(file, "x"));
  }
  StartBridge();
  EXPECT_FALSE(base::PathExists(dead));
  EXPECT_TRUE(base::PathExists(alive));
  EXPECT_TRUE(base::PathExists(unrelated));
}

IN_PROC_BROWSER_TEST_F(BridgeBrowserTest, SessionCloseStopsTheTasksNow) {
  StartBridge();
  auto [session, task_id] = StartTask();
  ASSERT_NE(task_id, 0);
  Reply reply = Talk({HelloLine(1, "test-client", session),
                      Line(2, "session.close", base::DictValue())},
                     2, /*wait_for_close=*/true);
  ASSERT_EQ(reply.lines.size(), 2u);
  EXPECT_TRUE(ResultOf(Parse(reply.lines[1])));
  EXPECT_TRUE(reply.closed);
  EXPECT_TRUE(base::test::RunUntil([&] { return !SpaceExists(task_id); }));
  EXPECT_EQ(server()->session_count_for_testing(), 0u);
}

}  // namespace
}  // namespace ai_chat::external_agent_bridge
