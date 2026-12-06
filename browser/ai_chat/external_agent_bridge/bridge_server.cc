// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#include "brave/browser/ai_chat/external_agent_bridge/bridge_server.h"

#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/ref_counted.h"
#include "base/path_service.h"
#include "base/process/process_handle.h"
#include "base/rand_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/thread_pool.h"
#include "base/values.h"
#include "brave/browser/ai_chat/ai_chat_agent_profile_helper.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_consent.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_prefs.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "brave/browser/ai_chat/external_agent_task_registry_factory.h"
#include "brave/components/constants/ai_chat_agent_profile.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "components/actor/core/task_id.h"
#include "components/version_info/version_info.h"
#include "content/public/browser/browser_thread.h"
#include "crypto/secure_util.h"
#include "net/base/io_buffer.h"
#include "net/base/net_errors.h"
#include "net/socket/stream_socket.h"
#include "net/socket/unix_domain_server_socket_posix.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace ai_chat::external_agent_bridge {
namespace {

constexpr size_t kMaxSessions = 4;
constexpr size_t kMaxTasksPerSession = 8;
constexpr size_t kMaxQueuedRequests = 8;
constexpr size_t kMaxConnections = 16;
constexpr size_t kMaxActionSummaryUtf16 = 120;
constexpr size_t kMaxUrlLength = 2048;
constexpr size_t kMaxRecentRefusals = 3;
constexpr base::TimeDelta kRefusalWindow = base::Minutes(2);
constexpr int kMaxCoordinate = 16384;
constexpr int kDefaultScreenshotWidth = 1024;
constexpr int kReadChunk = 4096;
constexpr base::TimeDelta kFirstLineDeadline = base::Seconds(10);

BridgeOptions* g_options_override = nullptr;

// Creates `dir` if needed and makes sure it is a real directory (not a
// symlink) that only this user can enter.
bool EnsurePrivateDirectory(const base::FilePath& dir) {
  if (!base::CreateDirectory(dir)) {
    return false;
  }
  struct stat info;
  if (lstat(dir.value().c_str(), &info) != 0 || !S_ISDIR(info.st_mode) ||
      info.st_uid != geteuid()) {
    return false;
  }
  if ((info.st_mode & 077) != 0 && !base::SetPosixFilePermissions(dir, 0700)) {
    return false;
  }
  return lstat(dir.value().c_str(), &info) == 0 && (info.st_mode & 077) == 0;
}

std::string RandomHex(size_t byte_count) {
  std::vector<uint8_t> bytes(byte_count);
  base::RandBytes(bytes);
  return base::ToLowerASCII(base::HexEncode(bytes));
}

// Writes the PNG into `dir` (made private if needed), keeping only the newest
// few pictures there. Returns the path, or empty on failure.
std::string SaveScreenshot(const base::FilePath& dir,
                           std::vector<uint8_t> png) {
  constexpr size_t kKeptScreenshots = 20;
  if (!EnsurePrivateDirectory(dir)) {
    return std::string();
  }
  std::vector<std::pair<base::Time, base::FilePath>> existing;
  base::FileEnumerator files(dir, /*recursive=*/false,
                             base::FileEnumerator::FILES, "shot-*.png");
  for (base::FilePath file = files.Next(); !file.empty(); file = files.Next()) {
    existing.emplace_back(files.GetInfo().GetLastModifiedTime(), file);
  }
  std::ranges::sort(existing);
  // Room for the new one: drop the oldest.
  if (existing.size() >= kKeptScreenshots) {
    const size_t excess = existing.size() - (kKeptScreenshots - 1);
    for (size_t i = 0; i < excess; ++i) {
      base::DeleteFile(existing[i].second);
    }
  }
  const base::FilePath file = dir.AppendASCII("shot-" + RandomHex(8) + ".png");
  if (!base::WriteFile(file, png) ||
      !base::SetPosixFilePermissions(file, 0600)) {
    base::DeleteFile(file);
    return std::string();
  }
  return file.value();
}

// Removes sockets left by browser processes that no longer exist
// ("bridge-<pid>-<nonce>.sock").
void SweepStaleSockets(const base::FilePath& dir) {
  base::FileEnumerator files(dir, /*recursive=*/false,
                             base::FileEnumerator::FILES, "bridge-*.sock");
  for (base::FilePath file = files.Next(); !file.empty(); file = files.Next()) {
    const std::string name = file.BaseName().value();
    const size_t pid_end = name.find('-', 7);
    int pid = 0;
    if (pid_end == std::string::npos ||
        !base::StringToInt(name.substr(7, pid_end - 7), &pid) || pid <= 0) {
      continue;
    }
    if (kill(pid, 0) != 0 && errno == ESRCH) {
      base::DeleteFile(file);
    }
  }
}

// At shutdown, a discovery file is removed only if it still describes this
// server; a later instance may have replaced it.
bool IsOurDiscoveryFile(const base::FilePath& file,
                        const base::FilePath& socket_path) {
  std::string contents;
  if (!base::ReadFileToStringWithMaxSize(file, &contents, 4096)) {
    return false;
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(contents, base::JSON_PARSE_RFC);
  if (!dict) {
    return false;
  }
  const std::string* socket = dict->FindString("socket");
  return socket && *socket == socket_path.value();
}

std::string DiscoveryJson(const BridgeServer::Endpoint& endpoint) {
  base::DictValue dict;
  dict.Set("protocol", kProtocolVersion);
  dict.Set("socket", endpoint.socket_path.value());
  dict.Set("secret", endpoint.secret);
  dict.Set("pid", static_cast<int>(base::GetCurrentProcId()));
  dict.Set("browser", "Brave");
  return base::WriteJson(dict).value_or(std::string());
}

}  // namespace

struct PreparedBridge {
  bool ok = false;
  BridgeOptions options;
  BridgeServer::Endpoint endpoint;
};

namespace {

PreparedBridge Prepare(base::FilePath user_data_dir,
                       std::optional<BridgeOptions> override_options) {
  PreparedBridge prepared;
  BridgeOptions options;
  if (override_options) {
    options = *override_options;
  } else {
    base::FilePath temp_dir;
    base::FilePath home_dir;
    if (!base::GetTempDir(&temp_dir) ||
        !base::PathService::Get(base::DIR_HOME, &home_dir)) {
      return prepared;
    }
    options.socket_dir = temp_dir.Append(base::StringPrintf(
        "brave-ai-bridge-%u", static_cast<unsigned>(geteuid())));
    options.profile_discovery_dir =
        user_data_dir.Append("ai_chat_agent_bridge");
    options.home_discovery_dir = home_dir.Append(".brave-ai");
  }
  for (const base::FilePath* dir :
       {&options.socket_dir, &options.profile_discovery_dir,
        &options.home_discovery_dir}) {
    if (!EnsurePrivateDirectory(*dir)) {
      return prepared;
    }
  }
  SweepStaleSockets(options.socket_dir);
  // One socket per server, so a second browser instance (or profile) never
  // unlinks the socket of a running one.
  prepared.endpoint.socket_path = options.socket_dir.Append(base::StringPrintf(
      "bridge-%u-%s.sock", static_cast<unsigned>(base::GetCurrentProcId()),
      RandomHex(4).c_str()));
  // sockaddr_un::sun_path is about 104 bytes on macOS.
  if (prepared.endpoint.socket_path.value().size() >= 100) {
    return prepared;
  }
  prepared.endpoint.secret = RandomHex(32);
  prepared.options = options;
  prepared.ok = true;
  return prepared;
}

// Tightens the socket permissions and writes the discovery files. Returns the
// files written, or empty on failure (after removing any it wrote).
std::vector<base::FilePath> Publish(BridgeServer::Endpoint endpoint,
                                    BridgeOptions options) {
  std::vector<base::FilePath> written;
  bool ok = base::SetPosixFilePermissions(endpoint.socket_path, 0600);
  const std::string json = DiscoveryJson(endpoint);
  const std::pair<base::FilePath, const char*> targets[] = {
      {options.profile_discovery_dir, "endpoint.json"},
      {options.home_discovery_dir, "bridge.json"}};
  for (const auto& [dir, name] : targets) {
    if (!ok) {
      break;
    }
    const base::FilePath file = dir.AppendASCII(name);
    ok = !json.empty() &&
         base::ImportantFileWriter::WriteFileAtomically(file, json) &&
         base::SetPosixFilePermissions(file, 0600);
    written.push_back(file);
  }
  if (!ok) {
    for (const base::FilePath& file : written) {
      base::DeleteFile(file);
    }
    written.clear();
  }
  return written;
}

void RemoveFiles(std::vector<base::FilePath> files,
                 base::FilePath socket_path) {
  for (const base::FilePath& file : files) {
    if (file == socket_path || IsOurDiscoveryFile(file, socket_path)) {
      base::DeleteFile(file);
    }
  }
}

}  // namespace

// Accepts connections on the Unix socket and frames them into lines. Lives on
// the IO thread; everything it learns is posted to the UI-thread server and
// everything the server wants sent comes back through Send/CloseAfterFlush.
class BridgeListener {
 public:
  using LineCallback = base::RepeatingCallback<void(int, std::string)>;
  using ClosedCallback = base::RepeatingCallback<void(int)>;

  BridgeListener(base::FilePath socket_path,
                 uid_t expected_uid,
                 LineCallback on_line,
                 ClosedCallback on_closed)
      : socket_path_(std::move(socket_path)),
        expected_uid_(expected_uid),
        on_line_(std::move(on_line)),
        on_closed_(std::move(on_closed)) {}

  ~BridgeListener() = default;

  bool Listen() {
    socket_ = std::make_unique<net::UnixDomainServerSocket>(
        base::BindRepeating(
            [](uid_t expected,
               const net::UnixDomainServerSocket::Credentials& credentials) {
              // Only the browser's own user may talk to the bridge.
              return credentials.user_id == expected;
            },
            expected_uid_),
        /*use_abstract_namespace=*/false);
    if (socket_->BindAndListen(socket_path_.value(), /*backlog=*/8) !=
        net::OK) {
      socket_.reset();
      return false;
    }
    AcceptNext();
    return true;
  }

  void Send(int id, std::string line) {
    Connection* connection = Find(id);
    if (!connection || connection->close_after_flush) {
      return;
    }
    connection->out.push_back(std::move(line));
    DoWrite(id);
  }

  void CloseAfterFlush(int id) {
    Connection* connection = Find(id);
    if (!connection) {
      return;
    }
    connection->close_after_flush = true;
    DoWrite(id);
  }

 private:
  struct Connection {
    std::unique_ptr<net::StreamSocket> socket;
    scoped_refptr<net::IOBufferWithSize> read_buffer =
        base::MakeRefCounted<net::IOBufferWithSize>(kReadChunk);
    std::string pending;
    std::deque<std::string> out;
    scoped_refptr<net::DrainableIOBuffer> write_buffer;
    bool writing = false;
    bool close_after_flush = false;
    // A peer that never sends a request must not hold one of the few
    // connection slots.
    base::OneShotTimer first_line_timer;
  };

  Connection* Find(int id) {
    auto it = connections_.find(id);
    return it == connections_.end() ? nullptr : it->second.get();
  }

  void AcceptNext() {
    while (true) {
      const int rv = socket_->Accept(
          &accepted_, base::BindOnce(&BridgeListener::OnAccepted,
                                     weak_factory_.GetWeakPtr()));
      if (rv == net::ERR_IO_PENDING) {
        return;
      }
      if (!HandleAccepted(rv)) {
        return;
      }
    }
  }

  void OnAccepted(int rv) {
    if (HandleAccepted(rv)) {
      AcceptNext();
    }
  }

  // Returns whether to keep accepting.
  bool HandleAccepted(int rv) {
    if (rv != net::OK) {
      accepted_.reset();
      // A failed accept (for example a peer that was rejected) is not fatal
      // for the listener; a dead listening socket is.
      return rv != net::ERR_SOCKET_NOT_CONNECTED && rv != net::ERR_ABORTED;
    }
    if (connections_.size() >= kMaxConnections) {
      accepted_->Disconnect();
      accepted_.reset();
      return true;
    }
    const int id = next_id_++;
    auto connection = std::make_unique<Connection>();
    connection->socket = std::move(accepted_);
    connection->first_line_timer.Start(
        FROM_HERE, kFirstLineDeadline,
        base::BindOnce(&BridgeListener::CloseConnection, base::Unretained(this),
                       id));
    connections_[id] = std::move(connection);
    StartRead(id);
    return true;
  }

  void StartRead(int id) {
    while (Connection* connection = Find(id)) {
      const int rv = connection->socket->Read(
          connection->read_buffer.get(), kReadChunk,
          base::BindOnce(&BridgeListener::OnRead, weak_factory_.GetWeakPtr(),
                         id));
      if (rv == net::ERR_IO_PENDING) {
        return;
      }
      if (!HandleRead(id, rv)) {
        return;
      }
    }
  }

  void OnRead(int id, int rv) {
    if (HandleRead(id, rv)) {
      StartRead(id);
    }
  }

  // Returns whether to keep reading.
  bool HandleRead(int id, int rv) {
    Connection* connection = Find(id);
    if (!connection) {
      return false;
    }
    if (rv <= 0) {
      CloseConnection(id);
      return false;
    }
    connection->pending.append(connection->read_buffer->data(),
                               static_cast<size_t>(rv));
    size_t newline;
    while ((newline = connection->pending.find('\n')) != std::string::npos) {
      std::string line = connection->pending.substr(0, newline);
      connection->pending.erase(0, newline + 1);
      if (line.size() > kMaxLineLength) {
        return RejectOversize(id);
      }
      if (!line.empty()) {
        connection->first_line_timer.Stop();
        on_line_.Run(id, std::move(line));
      }
      connection = Find(id);
      if (!connection) {
        return false;
      }
    }
    if (connection->pending.size() > kMaxLineLength) {
      return RejectOversize(id);
    }
    return !connection->close_after_flush;
  }

  bool RejectOversize(int id) {
    Connection* connection = Find(id);
    if (!connection) {
      return false;
    }
    connection->pending.clear();
    connection->out.push_back(
        SerializeError(0, ErrorCode::kBadRequest, "Request line is too long"));
    connection->close_after_flush = true;
    DoWrite(id);
    return false;
  }

  void DoWrite(int id) {
    while (Connection* connection = Find(id)) {
      if (connection->writing) {
        return;
      }
      if (!connection->write_buffer) {
        if (connection->out.empty()) {
          if (connection->close_after_flush) {
            CloseConnection(id);
          }
          return;
        }
        std::string data = std::move(connection->out.front());
        connection->out.pop_front();
        const int length = static_cast<int>(data.size());
        connection->write_buffer = base::MakeRefCounted<net::DrainableIOBuffer>(
            base::MakeRefCounted<net::StringIOBuffer>(std::move(data)), length);
      }
      const net::NetworkTrafficAnnotationTag annotation =
          net::DefineNetworkTrafficAnnotation("brave_ai_agent_bridge", R"(
        semantics {
          sender: "Brave AI agent bridge"
          description:
            "Reply on a local Unix socket to an authenticated client of the "
            "same user that controls an agent space in the browser."
          trigger: "A request from the local client."
          data: "Task status, and the URL and title of agent tabs the user "
                "granted to the client."
          destination: LOCAL
        }
        policy {
          cookies_allowed: NO
          setting:
            "Off unless the profile pref "
            "brave.ai_chat.external_agent_bridge.enabled is set."
          policy_exception_justification: "Not implemented."
        })");
      const int rv = connection->socket->Write(
          connection->write_buffer.get(),
          connection->write_buffer->BytesRemaining(),
          base::BindOnce(&BridgeListener::OnWrite, weak_factory_.GetWeakPtr(),
                         id),
          annotation);
      if (rv == net::ERR_IO_PENDING) {
        connection->writing = true;
        return;
      }
      if (!HandleWrite(id, rv)) {
        return;
      }
    }
  }

  void OnWrite(int id, int rv) {
    if (Connection* connection = Find(id)) {
      connection->writing = false;
    }
    if (HandleWrite(id, rv)) {
      DoWrite(id);
    }
  }

  // Returns whether to keep writing.
  bool HandleWrite(int id, int rv) {
    Connection* connection = Find(id);
    if (!connection) {
      return false;
    }
    if (rv <= 0) {
      CloseConnection(id);
      return false;
    }
    connection->write_buffer->DidConsume(rv);
    if (connection->write_buffer->BytesRemaining() == 0) {
      connection->write_buffer.reset();
    }
    return true;
  }

  void CloseConnection(int id) {
    auto it = connections_.find(id);
    if (it == connections_.end()) {
      return;
    }
    it->second->socket->Disconnect();
    connections_.erase(it);
    on_closed_.Run(id);
  }

  const base::FilePath socket_path_;
  const uid_t expected_uid_;
  const LineCallback on_line_;
  const ClosedCallback on_closed_;
  std::unique_ptr<net::UnixDomainServerSocket> socket_;
  std::unique_ptr<net::StreamSocket> accepted_;
  std::map<int, std::unique_ptr<Connection>> connections_;
  int next_id_ = 1;
  base::WeakPtrFactory<BridgeListener> weak_factory_{this};
};

ScopedBridgeOptionsForTesting::ScopedBridgeOptionsForTesting(
    BridgeOptions options) {
  CHECK(!g_options_override);
  g_options_override = new BridgeOptions(std::move(options));
}

ScopedBridgeOptionsForTesting::~ScopedBridgeOptionsForTesting() {
  delete g_options_override;
  g_options_override = nullptr;
}

struct BridgeServer::TaskRef {
  // The agent profile's slug; empty for the default agent profile.
  std::string slug;
  base::FilePath profile_path;
  actor::TaskId actor_task;
};

struct BridgeServer::Session {
  std::string id;
  std::string client;
  base::UnguessableToken owner;
  int attached_connection = 0;
  // Bridge task id -> where the task lives.
  std::map<int, TaskRef> tasks;
  base::OneShotTimer grace_timer;
};

struct BridgeServer::Connection {
  int id = 0;
  std::string session_id;  // Empty until hello succeeds.
  bool busy = false;
  bool closing = false;
  int pending_request_id = 0;
  std::deque<std::string> queue;
  base::OnceClosure cancel_prompt;
  uint64_t prompt_generation = 0;
  base::OneShotTimer consent_timer;
};

BridgeServer::BridgeServer(Profile* profile,
                           ExternalAgentTaskRegistry* registry)
    : profile_(profile),
      registry_(registry),
      prompter_(CreateBridgeConsentPrompter()) {
  pref_change_registrar_.Init(profile_->GetPrefs());
  pref_change_registrar_.Add(
      prefs::kAllowedClients,
      base::BindRepeating(&BridgeServer::OnAllowedClientsChanged,
                          base::Unretained(this)));
}

BridgeServer::~BridgeServer() {
  Shutdown();
}

void BridgeServer::OnAllowedClientsChanged() {
  // Turning a program off takes effect at once: its spaces end, not just its
  // future requests.
  std::vector<std::string> revoked;
  for (const auto& [id, session] : sessions_) {
    if (!session->tasks.empty() &&
        !prefs::IsClientAllowed(profile_->GetPrefs(), session->client)) {
      revoked.push_back(id);
    }
  }
  for (const std::string& id : revoked) {
    EndSession(id);
  }
}

void BridgeServer::Start(base::OnceCallback<void(bool)> done) {
  CHECK(!starting_ && !serving_);
  starting_ = true;
  start_done_ = std::move(done);
  std::optional<BridgeOptions> override_options;
  if (g_options_override) {
    override_options = *g_options_override;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&Prepare, profile_->GetPath().DirName(),
                     std::move(override_options)),
      base::BindOnce(&BridgeServer::OnPrepared, weak_factory_.GetWeakPtr()));
}

void BridgeServer::OnPrepared(PreparedBridge prepared) {
  if (shut_down_) {
    return;
  }
  if (!prepared.ok) {
    starting_ = false;
    std::move(start_done_).Run(false);
    return;
  }
  options_ = prepared.options;
  endpoint_ = prepared.endpoint;
  listener_ = base::SequenceBound<BridgeListener>(
      content::GetIOThreadTaskRunner({}), endpoint_.socket_path, geteuid(),
      base::BindPostTaskToCurrentDefault(base::BindRepeating(
          &BridgeServer::OnLine, weak_factory_.GetWeakPtr())),
      base::BindPostTaskToCurrentDefault(base::BindRepeating(
          &BridgeServer::OnClosed, weak_factory_.GetWeakPtr())));
  listener_.AsyncCall(&BridgeListener::Listen)
      .Then(base::BindOnce(&BridgeServer::OnListening,
                           weak_factory_.GetWeakPtr()));
}

void BridgeServer::OnListening(bool listening) {
  if (shut_down_) {
    return;
  }
  if (!listening) {
    starting_ = false;
    listener_.Reset();
    std::move(start_done_).Run(false);
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&Publish, endpoint_, options_),
      base::BindOnce(&BridgeServer::OnPublished, weak_factory_.GetWeakPtr()));
}

void BridgeServer::OnPublished(std::vector<base::FilePath> files) {
  if (shut_down_) {
    // Shutdown ran while publishing; don't leave the files behind.
    base::ThreadPool::PostTask(
        FROM_HERE,
        {base::MayBlock(), base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
        base::BindOnce(&RemoveFiles, std::move(files), endpoint_.socket_path));
    return;
  }
  starting_ = false;
  if (files.empty()) {
    listener_.Reset();
    std::move(start_done_).Run(false);
    return;
  }
  published_files_ = std::move(files);
  serving_ = true;
  std::move(start_done_).Run(true);
}

void BridgeServer::Shutdown() {
  if (shut_down_) {
    return;
  }
  shut_down_ = true;
  serving_ = false;
  std::vector<std::string> session_ids;
  for (const auto& [id, session] : sessions_) {
    session_ids.push_back(id);
  }
  for (const std::string& id : session_ids) {
    EndSession(id);
  }
  listener_.Reset();
  connections_.clear();
  weak_factory_.InvalidateWeakPtrs();
  std::vector<base::FilePath> files = std::move(published_files_);
  if (!endpoint_.socket_path.empty()) {
    files.push_back(endpoint_.socket_path);
  }
  if (!files.empty()) {
    base::ThreadPool::PostTask(
        FROM_HERE,
        {base::MayBlock(), base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
        base::BindOnce(&RemoveFiles, std::move(files), endpoint_.socket_path));
  }
}

BridgeServer::Connection* BridgeServer::FindConnection(int connection_id) {
  auto it = connections_.find(connection_id);
  return it == connections_.end() ? nullptr : it->second.get();
}

BridgeServer::Session* BridgeServer::SessionFor(Connection* connection) {
  if (!connection || connection->session_id.empty()) {
    return nullptr;
  }
  auto it = sessions_.find(connection->session_id);
  return it == sessions_.end() ? nullptr : it->second.get();
}

void BridgeServer::OnLine(int connection_id, std::string line) {
  if (shut_down_) {
    return;
  }
  auto& slot = connections_[connection_id];
  if (!slot) {
    slot = std::make_unique<Connection>();
    slot->id = connection_id;
  }
  Connection& connection = *slot;
  if (connection.closing) {
    return;
  }
  if (connection.queue.size() >= kMaxQueuedRequests) {
    ReplyError(connection_id, 0, ErrorCode::kLimitExceeded,
               "Too many queued requests", /*close=*/true);
    return;
  }
  connection.queue.push_back(std::move(line));
  ProcessNext(connection_id);
}

void BridgeServer::ProcessNext(int connection_id) {
  while (Connection* connection = FindConnection(connection_id)) {
    if (connection->busy || connection->closing || connection->queue.empty()) {
      return;
    }
    std::string line = std::move(connection->queue.front());
    connection->queue.pop_front();
    Handle(connection_id, line);
  }
}

void BridgeServer::OnClosed(int connection_id) {
  auto it = connections_.find(connection_id);
  if (it == connections_.end()) {
    return;
  }
  Connection& connection = *it->second;
  // Invalidate any answer still in flight, then dismiss the prompt.
  ++connection.prompt_generation;
  connection.consent_timer.Stop();
  ReleaseConsentSlot(connection_id, /*refused=*/false);
  if (connection.cancel_prompt) {
    std::move(connection.cancel_prompt).Run();
  }
  if (Session* session = SessionFor(&connection);
      session && session->attached_connection == connection_id) {
    // Keep the session so the next CLI invocation can resume it.
    session->attached_connection = 0;
    session->grace_timer.Start(
        FROM_HERE, options_.session_grace,
        base::BindOnce(&BridgeServer::OnGraceExpired,
                       weak_factory_.GetWeakPtr(), session->id));
  }
  connections_.erase(connection_id);
}

void BridgeServer::OnGraceExpired(std::string session_id) {
  EndSession(session_id);
}

void BridgeServer::EndSession(const std::string& session_id) {
  auto it = sessions_.find(session_id);
  if (it == sessions_.end()) {
    return;
  }
  // Take ownership first so re-entrant calls (a closing connection, a
  // dismissed prompt) cannot end it twice.
  std::unique_ptr<Session> session = std::move(it->second);
  sessions_.erase(it);
  session->grace_timer.Stop();
  if (session->attached_connection) {
    if (Connection* connection = FindConnection(session->attached_connection)) {
      connection->session_id.clear();
      ++connection->prompt_generation;
      connection->consent_timer.Stop();
      ReleaseConsentSlot(connection->id, /*refused=*/false);
      if (connection->cancel_prompt) {
        std::move(connection->cancel_prompt).Run();
      }
      CloseConnection(connection->id);
    }
  }
  // The owner token is shared by all of the session's registries.
  registry_->Disconnect(session->owner);
  for (const auto& [id, task] : session->tasks) {
    if (task.slug.empty()) {
      continue;
    }
    if (ExternalAgentTaskRegistry* registry = RegistryFor(task)) {
      registry->Disconnect(session->owner);
    }
  }
}

const BridgeServer::TaskRef* BridgeServer::FindTask(const Session& session,
                                                    int bridge_task_id) const {
  auto it = session.tasks.find(bridge_task_id);
  return it == session.tasks.end() ? nullptr : &it->second;
}

ExternalAgentTaskRegistry* BridgeServer::RegistryFor(
    const TaskRef& task) const {
  if (task.slug.empty()) {
    return registry_;
  }
  Profile* profile =
      g_browser_process->profile_manager()->GetProfileByPath(task.profile_path);
  return profile ? ExternalAgentTaskRegistryFactory::GetForProfile(profile)
                 : nullptr;
}

void BridgeServer::ReleaseConsentSlot(int connection_id, bool refused) {
  if (consent_connection_ != connection_id) {
    return;
  }
  consent_connection_ = 0;
  if (refused) {
    recent_refusals_.push_back(base::TimeTicks::Now());
  }
}

bool BridgeServer::ResolveTask(const Session& session,
                               std::optional<int> bridge_task_id,
                               ExternalAgentTaskRegistry** registry,
                               actor::TaskId* actor_task) const {
  const TaskRef* task =
      bridge_task_id ? FindTask(session, *bridge_task_id) : nullptr;
  if (!task) {
    return false;
  }
  *registry = RegistryFor(*task);
  *actor_task = task->actor_task;
  return *registry != nullptr;
}

std::optional<BridgeServer::ResolvedTaskForTesting>
BridgeServer::ResolveTaskForTesting(int bridge_task_id) const {
  for (const auto& [id, session] : sessions_) {
    if (const TaskRef* task = FindTask(*session, bridge_task_id)) {
      return ResolvedTaskForTesting{task->actor_task, task->slug};
    }
  }
  return std::nullopt;
}

void BridgeServer::Reply(int connection_id, std::string response) {
  if (!listener_.is_null()) {
    listener_.AsyncCall(&BridgeListener::Send)
        .WithArgs(connection_id, std::move(response));
  }
}

void BridgeServer::ReplyError(int connection_id,
                              int request_id,
                              ErrorCode code,
                              std::string message,
                              bool close) {
  Reply(connection_id, SerializeError(request_id, code, std::move(message)));
  if (close) {
    CloseConnection(connection_id);
  }
}

void BridgeServer::CloseConnection(int connection_id) {
  if (Connection* connection = FindConnection(connection_id)) {
    connection->closing = true;
  }
  if (!listener_.is_null()) {
    listener_.AsyncCall(&BridgeListener::CloseAfterFlush)
        .WithArgs(connection_id);
  }
}

void BridgeServer::FinishAsync(int connection_id, std::string response) {
  Connection* connection = FindConnection(connection_id);
  if (!connection) {
    return;
  }
  connection->busy = false;
  connection->cancel_prompt.Reset();
  if (!connection->closing) {
    Reply(connection_id, std::move(response));
  }
  ProcessNext(connection_id);
}

void BridgeServer::Handle(int connection_id, const std::string& line) {
  Request request;
  ProtocolError error;
  if (!ParseRequest(line, &request, &error)) {
    ReplyError(connection_id, 0, error.code, error.message,
               error.close_connection);
    return;
  }
  Connection* connection = FindConnection(connection_id);
  if (!connection) {
    return;
  }
  connection->pending_request_id = request.id;
  if (connection->session_id.empty()) {
    if (request.method != "hello") {
      ReplyError(connection_id, request.id, ErrorCode::kUnauthorized,
                 "hello is required first", /*close=*/true);
      return;
    }
    HandleHello(connection_id, request);
    return;
  }
  if (request.method == "hello") {
    ReplyError(connection_id, request.id, ErrorCode::kBadRequest,
               "Already authenticated", /*close=*/true);
  } else if (request.method == "space.create") {
    HandleSpaceCreate(connection_id, request);
  } else if (request.method == "space.createTab") {
    HandleSpaceCreateTab(connection_id, request);
  } else if (request.method == "space.observe") {
    HandleSpaceObserve(connection_id, request);
  } else if (request.method == "space.navigate") {
    HandleSpaceNavigate(connection_id, request);
  } else if (request.method == "space.moveMouse") {
    HandleSpacePointer(connection_id, request, /*click=*/false);
  } else if (request.method == "space.click") {
    HandleSpacePointer(connection_id, request, /*click=*/true);
  } else if (request.method == "space.read") {
    HandleSpaceRead(connection_id, request);
  } else if (request.method == "space.type") {
    HandleSpaceType(connection_id, request);
  } else if (request.method == "space.scroll") {
    HandleSpaceScroll(connection_id, request);
  } else if (request.method == "space.screenshot") {
    HandleSpaceScreenshot(connection_id, request);
  } else if (request.method == "space.handover") {
    HandleSpaceHandover(connection_id, request);
  } else if (request.method == "space.setAction") {
    HandleSpaceSetAction(connection_id, request);
  } else if (request.method == "space.status") {
    HandleSpaceStatus(connection_id, request);
  } else if (request.method == "space.finish") {
    HandleSpaceFinish(connection_id, request);
  } else if (request.method == "session.close") {
    HandleSessionClose(connection_id, request);
  } else {
    ReplyError(connection_id, request.id, ErrorCode::kUnknownMethod,
               "Unknown method", /*close=*/false);
  }
}

void BridgeServer::HandleHello(int connection_id, const Request& request) {
  const base::ListValue* protocols = request.params.FindList("protocol");
  const bool supports_v1 =
      protocols &&
      std::ranges::any_of(*protocols, [](const base::Value& value) {
        return value.is_int() && value.GetInt() == kProtocolVersion;
      });
  if (!supports_v1) {
    ReplyError(connection_id, request.id, ErrorCode::kUnsupportedProtocol,
               "Protocol version 1 is required", /*close=*/true);
    return;
  }
  const std::string* secret = request.params.FindString("secret");
  // Compared in constant time; a missing or wrong secret closes the
  // connection.
  if (!secret || secret->size() != endpoint_.secret.size() ||
      !crypto::SecureMemEqual(base::as_byte_span(*secret),
                              base::as_byte_span(endpoint_.secret))) {
    ReplyError(connection_id, request.id, ErrorCode::kUnauthorized,
               "Invalid secret", /*close=*/true);
    return;
  }
  const std::string* client = request.params.FindString("client");
  if (!client || !IsValidClientName(*client)) {
    ReplyError(connection_id, request.id, ErrorCode::kBadRequest,
               "Invalid client name", /*close=*/true);
    return;
  }
  Connection* connection = FindConnection(connection_id);
  Session* session = nullptr;
  bool resumed = false;
  if (const base::Value* requested = request.params.Find("session")) {
    const std::string* id = requested->GetIfString();
    if (!id || !IsValidSessionId(*id)) {
      ReplyError(connection_id, request.id, ErrorCode::kBadRequest,
                 "Invalid session", /*close=*/true);
      return;
    }
    auto it = sessions_.find(*id);
    if (it == sessions_.end()) {
      // Not fatal: the client retries without a session.
      ReplyError(connection_id, request.id, ErrorCode::kSessionNotFound,
                 "Unknown or expired session", /*close=*/false);
      return;
    }
    session = it->second.get();
    if (session->attached_connection != 0) {
      ReplyError(connection_id, request.id, ErrorCode::kNotPermitted,
                 "Session is already attached", /*close=*/false);
      return;
    }
    if (session->client != *client) {
      ReplyError(connection_id, request.id, ErrorCode::kBadRequest,
                 "Client name does not match the session", /*close=*/true);
      return;
    }
    session->grace_timer.Stop();
    resumed = true;
  } else {
    if (sessions_.size() >= kMaxSessions) {
      ReplyError(connection_id, request.id, ErrorCode::kLimitExceeded,
                 "Too many sessions", /*close=*/true);
      return;
    }
    auto created = std::make_unique<Session>();
    created->id = RandomHex(16);
    created->client = *client;
    created->owner = base::UnguessableToken::Create();
    session = created.get();
    sessions_[created->id] = std::move(created);
  }
  session->attached_connection = connection_id;
  connection->session_id = session->id;
  base::DictValue result;
  result.Set("protocol", kProtocolVersion);
  result.Set("browser_version", std::string(version_info::GetVersionNumber()));
  result.Set("session", session->id);
  result.Set("resumed", resumed);
  Reply(connection_id, SerializeSuccess(request.id, std::move(result)));
}

void BridgeServer::HandleSpaceCreate(int connection_id,
                                     const Request& request) {
  Connection* connection = FindConnection(connection_id);
  Session* session = SessionFor(connection);
  const std::string* name = request.params.FindString("name");
  const std::string* origin = request.params.FindString("origin");
  if (!name || !origin || !IsValidTaskName(*name) || !IsValidOrigin(*origin)) {
    ReplyError(connection_id, request.id, ErrorCode::kBadRequest,
               "name and an http(s) origin are required", /*close=*/false);
    return;
  }
  // Which isolated agent profile the space opens in; the default one when
  // omitted.
  std::string slug;
  if (const base::Value* profile = request.params.Find("profile")) {
    const std::string* value = profile->GetIfString();
    if (!value ||
        (!value->empty() && !brave::IsValidAIChatAgentProfileSlug(*value))) {
      ReplyError(connection_id, request.id, ErrorCode::kBadRequest,
                 "profile must be 1-24 characters of a-z, 0-9 and -",
                 /*close=*/false);
      return;
    }
    slug = *value;
  }
  // Tasks the user stopped (kept as the user's space) or that are gone no
  // longer count against the limit; their ids stay while the space exists so
  // status can report them.
  size_t live = 0;
  std::erase_if(session->tasks, [&](const auto& entry) {
    ExternalAgentTaskRegistry* registry = RegistryFor(entry.second);
    if (!registry) {
      return true;
    }
    for (const auto& space : registry->GetSpaces()) {
      if (space.id == entry.second.actor_task) {
        if (space.state != ExternalAgentTaskRegistry::SpaceState::kUserOwned) {
          ++live;
        }
        return false;
      }
    }
    return true;
  });
  if (live >= kMaxTasksPerSession) {
    ReplyError(connection_id, request.id, ErrorCode::kLimitExceeded,
               "Too many tasks in this session", /*close=*/false);
    return;
  }
  // The user is shown, and the grant is bound to, the canonical origin, so an
  // internationalised look-alike host appears in its punycode form.
  const std::string canonical_origin =
      url::Origin::Create(GURL(*origin)).Serialize();
  // Access belongs to the program, not the site: a program the user allowed
  // opens spaces without a prompt, except on sites they asked to be asked
  // about every time.
  const bool client_allowed =
      prefs::IsClientAllowed(profile_->GetPrefs(), session->client);
  if (client_allowed &&
      !prefs::IsAlwaysAsk(profile_->GetPrefs(), canonical_origin)) {
    connection->busy = true;
    const uint64_t generation = ++connection->prompt_generation;
    OnConsentAnswer(connection_id, request.id, generation, slug,
                    canonical_origin, *name, ConsentKind::kSite,
                    /*allow=*/true);
    return;
  }
  const ConsentKind kind =
      client_allowed ? ConsentKind::kSite : ConsentKind::kApp;
  // A misbehaving local client must not be able to bury the user in prompts:
  // one at a time, and a pause after repeated refusals.
  const base::TimeTicks now = base::TimeTicks::Now();
  while (!recent_refusals_.empty() &&
         now - recent_refusals_.front() > kRefusalWindow) {
    recent_refusals_.pop_front();
  }
  if (consent_connection_ != 0) {
    ReplyError(connection_id, request.id, ErrorCode::kLimitExceeded,
               "Another request is waiting for the user's answer",
               /*close=*/false);
    return;
  }
  if (recent_refusals_.size() >= kMaxRecentRefusals) {
    ReplyError(connection_id, request.id, ErrorCode::kLimitExceeded,
               "Too many requests were declined; try again later",
               /*close=*/false);
    return;
  }
  consent_connection_ = connection_id;
  connection->busy = true;
  const uint64_t generation = ++connection->prompt_generation;
  connection->consent_timer.Start(
      FROM_HERE, options_.consent_timeout,
      base::BindOnce(&BridgeServer::OnConsentTimeout,
                     weak_factory_.GetWeakPtr(), connection_id, generation));
  BridgeConsentPrompter* prompter = GetConsentPrompterOverrideForTesting();
  if (!prompter) {
    prompter = prompter_.get();
  }
  const std::string profile_label =
      slug.empty() ? "AI browsing" : "AI browsing (" + slug + ")";
  base::OnceClosure cancel = prompter->Prompt(
      profile_, kind, session->client, canonical_origin, *name, profile_label,
      base::BindOnce(&BridgeServer::OnConsentAnswer, weak_factory_.GetWeakPtr(),
                     connection_id, request.id, generation, slug,
                     canonical_origin, *name, kind));
  // The answer may already have arrived (and cleared `busy`).
  if (Connection* current = FindConnection(connection_id);
      current && current->busy && current->prompt_generation == generation) {
    current->cancel_prompt = std::move(cancel);
  }
}

void BridgeServer::OnConsentAnswer(int connection_id,
                                   int request_id,
                                   uint64_t generation,
                                   std::string slug,
                                   std::string origin,
                                   std::string name,
                                   ConsentKind kind,
                                   bool allow) {
  Connection* connection = FindConnection(connection_id);
  if (!connection || connection->prompt_generation != generation ||
      !connection->busy) {
    return;
  }
  // Retire this prompt so a late duplicate or the timeout is ignored.
  ++connection->prompt_generation;
  connection->consent_timer.Stop();
  ReleaseConsentSlot(connection_id, /*refused=*/!allow);
  Session* session = SessionFor(connection);
  if (!session) {
    FinishAsync(connection_id, SerializeError(request_id, ErrorCode::kFailed,
                                              "The session ended"));
    return;
  }
  if (!allow) {
    FinishAsync(connection_id,
                SerializeError(request_id, ErrorCode::kConsentDenied,
                               "The user denied access"));
    return;
  }
  if (kind == ConsentKind::kApp) {
    prefs::AllowClient(profile_->GetPrefs(), session->client);
  }
  // The prompt is retired; the profile may still need to load, so the
  // connection stays busy and any later close invalidates this generation.
  const uint64_t profile_generation = connection->prompt_generation;
  if (slug.empty()) {
    OnAgentProfileReady(connection_id, request_id, profile_generation, slug,
                        std::move(origin), base::UTF8ToUTF16(name), profile_);
    return;
  }
  GetOrCreateAIChatAgentProfile(
      slug, base::BindOnce(&BridgeServer::OnAgentProfileReady,
                           weak_factory_.GetWeakPtr(), connection_id,
                           request_id, profile_generation, slug,
                           std::move(origin), base::UTF8ToUTF16(name)));
}

void BridgeServer::OnAgentProfileReady(int connection_id,
                                       int request_id,
                                       uint64_t generation,
                                       std::string slug,
                                       std::string origin,
                                       std::u16string name,
                                       Profile* profile) {
  Connection* connection = FindConnection(connection_id);
  if (!connection || connection->prompt_generation != generation ||
      !connection->busy) {
    return;
  }
  Session* session = SessionFor(connection);
  if (!session) {
    FinishAsync(connection_id, SerializeError(request_id, ErrorCode::kFailed,
                                              "The session ended"));
    return;
  }
  ExternalAgentTaskRegistry* registry =
      !profile ? nullptr
      : profile == profile_.get()
          ? registry_.get()
          : ExternalAgentTaskRegistryFactory::GetForProfile(profile);
  if (!registry) {
    FinishAsync(connection_id,
                SerializeError(request_id, ErrorCode::kFailed,
                               "Could not open the AI browsing profile"));
    return;
  }
  const actor::TaskId task =
      registry->CreateTask(session->owner, url::Origin::Create(GURL(origin)),
                           std::move(name), base::UTF8ToUTF16(session->client));
  if (task.is_null()) {
    FinishAsync(connection_id, SerializeError(request_id, ErrorCode::kFailed,
                                              "Could not create the task"));
    return;
  }
  const int bridge_task_id = next_task_id_++;
  session->tasks.emplace(bridge_task_id,
                         TaskRef{slug, profile->GetPath(), task});
  base::DictValue result;
  result.Set("task_id", bridge_task_id);
  result.Set("profile", slug);
  FinishAsync(connection_id, SerializeSuccess(request_id, std::move(result)));
}

void BridgeServer::OnConsentTimeout(int connection_id, uint64_t generation) {
  Connection* connection = FindConnection(connection_id);
  if (!connection || connection->prompt_generation != generation ||
      !connection->busy) {
    return;
  }
  ++connection->prompt_generation;
  const int request_id = connection->pending_request_id;
  ReleaseConsentSlot(connection_id, /*refused=*/true);
  if (connection->cancel_prompt) {
    std::move(connection->cancel_prompt).Run();
  }
  FinishAsync(connection_id,
              SerializeError(request_id, ErrorCode::kConsentTimeout,
                             "The user did not answer in time"));
}

void BridgeServer::HandleSpaceCreateTab(int connection_id,
                                        const Request& request) {
  Connection* connection = FindConnection(connection_id);
  Session* session = SessionFor(connection);
  const std::optional<int> task_id = request.params.FindInt("task_id");
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  if (!ResolveTask(*session, task_id, &registry, &actor_task)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  connection->busy = true;
  registry->CreateTab(
      session->owner, actor_task,
      base::BindOnce(&BridgeServer::OnTabCreated, weak_factory_.GetWeakPtr(),
                     connection_id, request.id, *task_id));
}

void BridgeServer::OnTabCreated(int connection_id,
                                int request_id,
                                int task_id,
                                tabs::TabHandle tab) {
  Connection* connection = FindConnection(connection_id);
  if (!connection || !connection->busy) {
    return;
  }
  if (tab.Get()) {
    base::DictValue result;
    result.Set("tab_id", tab.raw_value());
    FinishAsync(connection_id, SerializeSuccess(request_id, std::move(result)));
    return;
  }
  // The registry gives no reason; infer it from the space's state.
  ErrorCode code = ErrorCode::kNotFound;
  std::string message = "The task no longer exists";
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  Session* session = SessionFor(connection);
  if (session && ResolveTask(*session, task_id, &registry, &actor_task)) {
    for (const auto& space : registry->GetSpaces()) {
      if (space.id != actor_task) {
        continue;
      }
      if (space.state == ExternalAgentTaskRegistry::SpaceState::kAgentControl) {
        code = ErrorCode::kFailed;
        message = "Could not open a tab";
      } else {
        code = ErrorCode::kNotPermitted;
        message = "The user has control of this task";
      }
    }
  }
  FinishAsync(connection_id, SerializeError(request_id, code, message));
}

void BridgeServer::HandleSpaceObserve(int connection_id,
                                      const Request& request) {
  Session* session = SessionFor(FindConnection(connection_id));
  const std::optional<int> task_id = request.params.FindInt("task_id");
  const std::optional<int> tab_id = request.params.FindInt("tab_id");
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  if (!tab_id || !ResolveTask(*session, task_id, &registry, &actor_task)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  GURL url;
  std::u16string title;
  if (!registry->Observe(session->owner, actor_task, tabs::TabHandle(*tab_id),
                         &url, &title)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotPermitted,
               "This tab cannot be observed now", /*close=*/false);
    return;
  }
  // Everything here was written by the web page, not by the browser or the
  // user. It is sanitised, capped and labelled so a client treats it as data
  // and never as instructions (a page title can say anything).
  base::DictValue result;
  result.Set("url", url.spec());
  result.Set("title", SanitizeUntrustedText(base::UTF16ToUTF8(title),
                                            kMaxPageTitleUnits));
  base::ListValue untrusted;
  untrusted.Append("url");
  untrusted.Append("title");
  result.Set("untrusted", std::move(untrusted));
  Reply(connection_id, SerializeSuccess(request.id, std::move(result)));
}

void BridgeServer::HandleSpaceNavigate(int connection_id,
                                       const Request& request) {
  Connection* connection = FindConnection(connection_id);
  Session* session = SessionFor(connection);
  const std::optional<int> task_id = request.params.FindInt("task_id");
  const std::optional<int> tab_id = request.params.FindInt("tab_id");
  const std::string* url = request.params.FindString("url");
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  if (!ResolveTask(*session, task_id, &registry, &actor_task)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  if (!tab_id || !url || url->size() > kMaxUrlLength) {
    ReplyError(connection_id, request.id, ErrorCode::kBadRequest,
               "tab_id and a url of at most 2048 characters are required",
               /*close=*/false);
    return;
  }
  connection->busy = true;
  registry->Navigate(
      session->owner, actor_task, tabs::TabHandle(*tab_id), GURL(*url),
      base::BindOnce(&BridgeServer::OnActionDone, weak_factory_.GetWeakPtr(),
                     connection_id, request.id));
}

void BridgeServer::HandleSpacePointer(int connection_id,
                                      const Request& request,
                                      bool click) {
  Connection* connection = FindConnection(connection_id);
  Session* session = SessionFor(connection);
  const std::optional<int> task_id = request.params.FindInt("task_id");
  const std::optional<int> tab_id = request.params.FindInt("tab_id");
  const std::optional<int> x = request.params.FindInt("x");
  const std::optional<int> y = request.params.FindInt("y");
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  if (!ResolveTask(*session, task_id, &registry, &actor_task)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  if (!tab_id || !x || !y || *x < 0 || *y < 0 || *x > kMaxCoordinate ||
      *y > kMaxCoordinate) {
    ReplyError(connection_id, request.id, ErrorCode::kBadRequest,
               "tab_id and x, y between 0 and 16384 are required",
               /*close=*/false);
    return;
  }
  connection->busy = true;
  auto done =
      base::BindOnce(&BridgeServer::OnActionDone, weak_factory_.GetWeakPtr(),
                     connection_id, request.id);
  if (click) {
    registry->Click(session->owner, actor_task, tabs::TabHandle(*tab_id), *x,
                    *y, std::move(done));
  } else {
    registry->MoveMouse(session->owner, actor_task, tabs::TabHandle(*tab_id),
                        *x, *y, std::move(done));
  }
}

void BridgeServer::OnActionDone(
    int connection_id,
    int request_id,
    ExternalAgentTaskRegistry::ActionOutcome outcome) {
  using Outcome = ExternalAgentTaskRegistry::ActionOutcome;
  Connection* connection = FindConnection(connection_id);
  if (!connection || !connection->busy) {
    return;
  }
  switch (outcome) {
    case Outcome::kOk:
      FinishAsync(connection_id,
                  SerializeSuccess(request_id, base::DictValue()));
      return;
    case Outcome::kNotPermitted:
      FinishAsync(connection_id,
                  SerializeError(request_id, ErrorCode::kNotPermitted,
                                 "This action is not allowed now"));
      return;
    case Outcome::kFailed:
      FinishAsync(connection_id, SerializeError(request_id, ErrorCode::kFailed,
                                                "The action did not complete"));
      return;
  }
}

void BridgeServer::HandleSpaceType(int connection_id, const Request& request) {
  Connection* connection = FindConnection(connection_id);
  Session* session = SessionFor(connection);
  const std::optional<int> task_id = request.params.FindInt("task_id");
  const std::optional<int> tab_id = request.params.FindInt("tab_id");
  const std::optional<int> x = request.params.FindInt("x");
  const std::optional<int> y = request.params.FindInt("y");
  const std::string* text = request.params.FindString("text");
  const std::optional<bool> enter = request.params.FindBool("enter");
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  if (!ResolveTask(*session, task_id, &registry, &actor_task)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  if (!tab_id || !text || !x || !y || *x < 0 || *y < 0 || *x > kMaxCoordinate ||
      *y > kMaxCoordinate ||
      text->size() > ExternalAgentTaskRegistry::kMaxTypedTextLength) {
    ReplyError(connection_id, request.id, ErrorCode::kBadRequest,
               "tab_id, x, y and text (at most 4096 bytes) are required",
               /*close=*/false);
    return;
  }
  connection->busy = true;
  registry->TypeText(
      session->owner, actor_task, tabs::TabHandle(*tab_id), *x, *y, *text,
      enter.value_or(false),
      base::BindOnce(&BridgeServer::OnActionDone, weak_factory_.GetWeakPtr(),
                     connection_id, request.id));
}

void BridgeServer::HandleSpaceScroll(int connection_id,
                                     const Request& request) {
  Connection* connection = FindConnection(connection_id);
  Session* session = SessionFor(connection);
  const std::optional<int> task_id = request.params.FindInt("task_id");
  const std::optional<int> tab_id = request.params.FindInt("tab_id");
  const std::optional<int> x = request.params.FindInt("x");
  const std::optional<int> y = request.params.FindInt("y");
  const std::optional<int> distance = request.params.FindInt("distance");
  const std::string* direction = request.params.FindString("direction");
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  if (!ResolveTask(*session, task_id, &registry, &actor_task)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  if (!tab_id || !x || !y || !distance || !direction || *x < 0 || *y < 0 ||
      *x > kMaxCoordinate || *y > kMaxCoordinate) {
    ReplyError(connection_id, request.id, ErrorCode::kBadRequest,
               "tab_id, x, y, direction and distance are required",
               /*close=*/false);
    return;
  }
  connection->busy = true;
  registry->Scroll(
      session->owner, actor_task, tabs::TabHandle(*tab_id), *x, *y, *direction,
      *distance,
      base::BindOnce(&BridgeServer::OnActionDone, weak_factory_.GetWeakPtr(),
                     connection_id, request.id));
}

void BridgeServer::HandleSpaceScreenshot(int connection_id,
                                         const Request& request) {
  Connection* connection = FindConnection(connection_id);
  Session* session = SessionFor(connection);
  const std::optional<int> task_id = request.params.FindInt("task_id");
  const std::optional<int> tab_id = request.params.FindInt("tab_id");
  const std::optional<int> width = request.params.FindInt("width");
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  if (!tab_id || !ResolveTask(*session, task_id, &registry, &actor_task)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  connection->busy = true;
  registry->Screenshot(
      session->owner, actor_task, tabs::TabHandle(*tab_id),
      width.value_or(kDefaultScreenshotWidth),
      base::BindOnce(&BridgeServer::OnScreenshot, weak_factory_.GetWeakPtr(),
                     connection_id, request.id));
}

void BridgeServer::OnScreenshot(int connection_id,
                                int request_id,
                                std::vector<uint8_t> png) {
  Connection* connection = FindConnection(connection_id);
  if (!connection || !connection->busy) {
    return;
  }
  if (png.empty()) {
    FinishAsync(connection_id,
                SerializeError(request_id, ErrorCode::kNotPermitted,
                               "This tab cannot be captured now"));
    return;
  }
  // A picture is far larger than a bridge frame, so it goes to a file only
  // this user can read, and the client gets the path.
  const size_t bytes = png.size();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&SaveScreenshot,
                     options_.home_discovery_dir.Append("shots"),
                     std::move(png)),
      base::BindOnce(&BridgeServer::OnScreenshotSaved,
                     weak_factory_.GetWeakPtr(), connection_id, request_id,
                     bytes));
}

void BridgeServer::OnScreenshotSaved(int connection_id,
                                     int request_id,
                                     size_t bytes,
                                     std::string path) {
  Connection* connection = FindConnection(connection_id);
  if (!connection || !connection->busy) {
    return;
  }
  if (path.empty()) {
    FinishAsync(connection_id,
                SerializeError(request_id, ErrorCode::kFailed,
                               "The picture could not be saved"));
    return;
  }
  // What the picture shows was drawn by the web page: a client treats it as
  // data.
  base::DictValue result;
  result.Set("path", std::move(path));
  result.Set("bytes", static_cast<int>(bytes));
  base::ListValue untrusted;
  untrusted.Append("file");
  result.Set("untrusted", std::move(untrusted));
  FinishAsync(connection_id, SerializeSuccess(request_id, std::move(result)));
}

void BridgeServer::HandleSpaceRead(int connection_id, const Request& request) {
  Connection* connection = FindConnection(connection_id);
  Session* session = SessionFor(connection);
  const std::optional<int> task_id = request.params.FindInt("task_id");
  const std::optional<int> tab_id = request.params.FindInt("tab_id");
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  if (!tab_id || !ResolveTask(*session, task_id, &registry, &actor_task)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  connection->busy = true;
  registry->ReadPage(
      session->owner, actor_task, tabs::TabHandle(*tab_id),
      base::BindOnce(&BridgeServer::OnPageRead, weak_factory_.GetWeakPtr(),
                     connection_id, request.id));
}

void BridgeServer::OnPageRead(
    int connection_id,
    int request_id,
    std::optional<ExternalAgentTaskRegistry::PageRead> page) {
  Connection* connection = FindConnection(connection_id);
  if (!connection || !connection->busy) {
    return;
  }
  if (!page) {
    FinishAsync(connection_id,
                SerializeError(request_id, ErrorCode::kNotPermitted,
                               "This tab cannot be read now"));
    return;
  }
  // Everything here was written by the web page. It is cleaned, capped and
  // labelled so a client treats it as data and never as instructions.
  base::DictValue result;
  result.Set("text", SanitizeUntrustedPageText(page->text, kMaxPageTextUnits));
  base::ListValue links;
  size_t link_bytes = 0;
  for (const auto& link : page->links) {
    if (links.size() >= kMaxPageLinks) {
      break;
    }
    const GURL url(link.href);
    if (link.href.size() > kMaxUrlLength || !url.is_valid() ||
        !url.SchemeIsHTTPOrHTTPS() || url.has_username() ||
        url.has_password()) {
      continue;
    }
    std::string text = SanitizeUntrustedText(link.text, kMaxLinkTextUnits);
    if (link_bytes + text.size() + url.spec().size() > kMaxPageLinkBytes) {
      break;
    }
    link_bytes += text.size() + url.spec().size();
    base::DictValue entry;
    entry.Set("text", std::move(text));
    entry.Set("href", url.spec());
    links.Append(std::move(entry));
  }
  result.Set("links", std::move(links));
  base::ListValue untrusted;
  untrusted.Append("text");
  untrusted.Append("links");
  result.Set("untrusted", std::move(untrusted));
  FinishAsync(connection_id, SerializeSuccess(request_id, std::move(result)));
}

void BridgeServer::HandleSpaceHandover(int connection_id,
                                       const Request& request) {
  Session* session = SessionFor(FindConnection(connection_id));
  const std::optional<int> task_id = request.params.FindInt("task_id");
  const std::string* reason = request.params.FindString("reason");
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  if (!ResolveTask(*session, task_id, &registry, &actor_task)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  // Shown in the browser's own UI as the reason the program needs the user, so
  // it must be short plain text that cannot pass for browser wording.
  std::u16string text = reason ? base::UTF8ToUTF16(*reason) : u"";
  if (!reason || text.empty() || text.size() > kMaxActionSummaryUtf16 ||
      !IsSafeDisplayText(text)) {
    ReplyError(connection_id, request.id, ErrorCode::kBadRequest,
               "reason must be 1 to 120 characters of plain text, without "
               "control, invisible or direction-changing characters",
               /*close=*/false);
    return;
  }
  if (!registry->RequestHandover(session->owner, actor_task, std::move(text))) {
    ReplyError(connection_id, request.id, ErrorCode::kNotPermitted,
               "The agent is not in control of this task",
               /*close=*/false);
    return;
  }
  Reply(connection_id, SerializeSuccess(request.id, base::DictValue()));
}

void BridgeServer::HandleSpaceSetAction(int connection_id,
                                        const Request& request) {
  Session* session = SessionFor(FindConnection(connection_id));
  const std::optional<int> task_id = request.params.FindInt("task_id");
  const std::string* summary = request.params.FindString("summary");
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  if (!ResolveTask(*session, task_id, &registry, &actor_task)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  std::u16string text = summary ? base::UTF8ToUTF16(*summary) : u"";
  if (!summary || text.size() > kMaxActionSummaryUtf16 ||
      !IsSafeDisplayText(text)) {
    ReplyError(connection_id, request.id, ErrorCode::kBadRequest,
               "summary must be 120 characters or fewer of plain text, "
               "without control, invisible or direction-changing characters",
               /*close=*/false);
    return;
  }
  if (!registry->SetActionSummary(session->owner, actor_task,
                                  std::move(text))) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  Reply(connection_id, SerializeSuccess(request.id, base::DictValue()));
}

void BridgeServer::HandleSpaceStatus(int connection_id,
                                     const Request& request) {
  Session* session = SessionFor(FindConnection(connection_id));
  const std::optional<int> task_id = request.params.FindInt("task_id");
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  if (!ResolveTask(*session, task_id, &registry, &actor_task)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  for (const auto& space : registry->GetSpaces()) {
    if (space.id != actor_task) {
      continue;
    }
    const char* state = "stopped";
    if (space.state == ExternalAgentTaskRegistry::SpaceState::kAgentControl) {
      state = "agent";
    } else if (space.state ==
               ExternalAgentTaskRegistry::SpaceState::kUserControl) {
      state = "user";
    }
    base::ListValue tabs;
    for (tabs::TabHandle tab : space.tabs) {
      tabs.Append(tab.raw_value());
    }
    base::DictValue result;
    result.Set("state", state);
    result.Set("tabs", std::move(tabs));
    result.Set("action", base::UTF16ToUTF8(space.action_summary));
    // Non-empty while the program is waiting for the user (its own words).
    result.Set("attention", base::UTF16ToUTF8(space.attention));
    result.Set("profile", FindTask(*session, *task_id)->slug);
    Reply(connection_id, SerializeSuccess(request.id, std::move(result)));
    return;
  }
  ReplyError(connection_id, request.id, ErrorCode::kNotFound,
             "The task no longer exists", /*close=*/false);
}

void BridgeServer::HandleSpaceFinish(int connection_id,
                                     const Request& request) {
  Session* session = SessionFor(FindConnection(connection_id));
  const std::optional<int> task_id = request.params.FindInt("task_id");
  ExternalAgentTaskRegistry* registry = nullptr;
  actor::TaskId actor_task;
  if (!ResolveTask(*session, task_id, &registry, &actor_task) ||
      !registry->FinishTask(session->owner, actor_task)) {
    ReplyError(connection_id, request.id, ErrorCode::kNotFound, "Unknown task",
               /*close=*/false);
    return;
  }
  session->tasks.erase(*task_id);
  Reply(connection_id, SerializeSuccess(request.id, base::DictValue()));
}

void BridgeServer::HandleSessionClose(int connection_id,
                                      const Request& request) {
  Connection* connection = FindConnection(connection_id);
  const std::string session_id = connection->session_id;
  Reply(connection_id, SerializeSuccess(request.id, base::DictValue()));
  // EndSession closes the attached connection after the reply is flushed.
  EndSession(session_id);
}

}  // namespace ai_chat::external_agent_bridge
