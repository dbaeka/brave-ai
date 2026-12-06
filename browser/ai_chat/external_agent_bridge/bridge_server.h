// Copyright (c) 2026 The Brave Authors. All rights reserved.
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at https://mozilla.org/MPL/2.0/.

#ifndef BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_SERVER_H_
#define BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_SERVER_H_

#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/threading/sequence_bound.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/unguessable_token.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_consent.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_protocol.h"
#include "brave/browser/ai_chat/external_agent_task_registry.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/tabs/public/tab_interface.h"

class Profile;

namespace ai_chat::external_agent_bridge {

class BridgeConsentPrompter;
class BridgeListener;
struct PreparedBridge;

// Where the bridge keeps its files and how long it waits; the defaults are
// what ships, tests substitute temporary directories and short timeouts.
struct BridgeOptions {
  // Directory for the socket. Must be short: sockaddr_un paths are limited to
  // about 100 bytes, so this is under the per-user temp directory, not the
  // profile.
  base::FilePath socket_dir;
  // Directories that each receive endpoint.json (mode 0600).
  base::FilePath profile_discovery_dir;
  base::FilePath home_discovery_dir;
  base::TimeDelta session_grace = base::Seconds(120);
  base::TimeDelta consent_timeout = base::Seconds(60);
};

// For tests only: overrides the options for servers started while it lives.
class ScopedBridgeOptionsForTesting {
 public:
  explicit ScopedBridgeOptionsForTesting(BridgeOptions options);
  ~ScopedBridgeOptionsForTesting();
};

// Local, authenticated transport that lets an external client drive spaces in
// the agent profile through ExternalAgentTaskRegistry. See the protocol notes
// in bridge_protocol.h. Lives on the UI thread; socket I/O happens on the IO
// thread inside BridgeListener.
class BridgeServer {
 public:
  struct Endpoint {
    base::FilePath socket_path;
    std::string secret;
  };

  BridgeServer(Profile* profile, ExternalAgentTaskRegistry* registry);
  BridgeServer(const BridgeServer&) = delete;
  BridgeServer& operator=(const BridgeServer&) = delete;
  ~BridgeServer();

  // Prepares the directories and secret, starts listening, then publishes the
  // discovery files. `done` runs once with whether the server is serving.
  void Start(base::OnceCallback<void(bool)> done);

  // Ends every session (stopping its tasks), closes the socket and removes the
  // discovery files. Idempotent.
  void Shutdown();

  bool serving() const { return serving_; }
  const Endpoint& endpoint_for_testing() const { return endpoint_; }
  size_t session_count_for_testing() const { return sessions_.size(); }
  // The actor task and the profile slug behind a bridge task id, if any
  // session has it.
  struct ResolvedTaskForTesting {
    actor::TaskId actor_task;
    std::string slug;
  };
  std::optional<ResolvedTaskForTesting> ResolveTaskForTesting(
      int bridge_task_id) const;

 private:
  struct Session;
  struct Connection;
  // Where a bridge task lives: spaces of one client can be spread over several
  // isolated agent profiles, each with its own registry.
  struct TaskRef;

  void OnPrepared(PreparedBridge prepared);
  void OnListening(bool listening);
  void OnPublished(std::vector<base::FilePath> files);

  // Called from the IO thread (posted to the UI thread).
  void OnLine(int connection_id, std::string line);
  void OnClosed(int connection_id);

  void ProcessNext(int connection_id);
  void Handle(int connection_id, const std::string& line);
  void HandleHello(int connection_id, const Request& request);
  void HandleSpaceCreate(int connection_id, const Request& request);
  void HandleSpaceCreateTab(int connection_id, const Request& request);
  void HandleSpaceObserve(int connection_id, const Request& request);
  void HandleSpaceNavigate(int connection_id, const Request& request);
  // space.moveMouse and space.click.
  void HandleSpacePointer(int connection_id,
                          const Request& request,
                          bool click);
  void OnActionDone(int connection_id,
                    int request_id,
                    ExternalAgentTaskRegistry::ActionOutcome outcome);
  void HandleSpaceRead(int connection_id, const Request& request);
  void HandleSpaceType(int connection_id, const Request& request);
  void HandleSpaceScroll(int connection_id, const Request& request);
  void HandleSpaceScreenshot(int connection_id, const Request& request);
  void OnScreenshot(int connection_id,
                    int request_id,
                    std::vector<uint8_t> png);
  void OnScreenshotSaved(int connection_id,
                         int request_id,
                         size_t bytes,
                         std::string path);
  void OnPageRead(int connection_id,
                  int request_id,
                  std::optional<ExternalAgentTaskRegistry::PageRead> page);
  void HandleSpaceHandover(int connection_id, const Request& request);
  void HandleSpaceSetAction(int connection_id, const Request& request);
  void HandleSpaceStatus(int connection_id, const Request& request);
  void HandleSpaceFinish(int connection_id, const Request& request);
  void HandleSessionClose(int connection_id, const Request& request);

  void OnConsentAnswer(int connection_id,
                       int request_id,
                       uint64_t generation,
                       std::string slug,
                       std::string origin,
                       std::string name,
                       ConsentKind kind,
                       bool allow);
  void OnConsentTimeout(int connection_id, uint64_t generation);
  // Ends the sessions of any program that is no longer allowed.
  void OnAllowedClientsChanged();
  // The agent profile for the granted task has loaded (or failed to).
  void OnAgentProfileReady(int connection_id,
                           int request_id,
                           uint64_t generation,
                           std::string slug,
                           std::string origin,
                           std::u16string name,
                           Profile* profile);
  void OnTabCreated(int connection_id,
                    int request_id,
                    int task_id,
                    tabs::TabHandle tab);

  // Replies to the request that made the connection busy and resumes the
  // queue.
  void FinishAsync(int connection_id, std::string response);
  void Reply(int connection_id, std::string response);
  void ReplyError(int connection_id,
                  int request_id,
                  ErrorCode code,
                  std::string message,
                  bool close);
  void CloseConnection(int connection_id);

  void EndSession(const std::string& session_id);
  void OnGraceExpired(std::string session_id);

  Connection* FindConnection(int connection_id);
  // The session of an authenticated connection, or null.
  Session* SessionFor(Connection* connection);
  // The session's task with this bridge id, or null.
  const TaskRef* FindTask(const Session& session, int bridge_task_id) const;
  // The registry of the profile the task lives in; null when that profile has
  // been closed.
  ExternalAgentTaskRegistry* RegistryFor(const TaskRef& task) const;
  // Frees the single consent prompt slot if `connection_id` holds it; a
  // refusal (Deny, close, timeout) counts toward the back-off.
  void ReleaseConsentSlot(int connection_id, bool refused);
  // Resolves one of the session's bridge task ids to its registry and actor
  // task. False when the id is unknown to the session or its profile has been
  // closed; callers answer not_found.
  bool ResolveTask(const Session& session,
                   std::optional<int> bridge_task_id,
                   ExternalAgentTaskRegistry** registry,
                   actor::TaskId* actor_task) const;

  raw_ptr<Profile> profile_;
  raw_ptr<ExternalAgentTaskRegistry> registry_;
  PrefChangeRegistrar pref_change_registrar_;
  std::unique_ptr<BridgeConsentPrompter> prompter_;
  BridgeOptions options_;
  Endpoint endpoint_;
  base::OnceCallback<void(bool)> start_done_;
  bool starting_ = false;
  bool serving_ = false;
  bool shut_down_ = false;
  std::vector<base::FilePath> published_files_;
  base::SequenceBound<BridgeListener> listener_;
  std::map<std::string, std::unique_ptr<Session>> sessions_;
  std::map<int, std::unique_ptr<Connection>> connections_;
  // Bridge task ids are unique across profiles, so clients never see (or
  // collide on) the per-profile actor ids.
  int next_task_id_ = 1;
  // The connection whose consent prompt is on screen, if any: only one at a
  // time. Recent refusals pause new requests.
  int consent_connection_ = 0;
  base::circular_deque<base::TimeTicks> recent_refusals_;
  base::WeakPtrFactory<BridgeServer> weak_factory_{this};
};

}  // namespace ai_chat::external_agent_bridge

#endif  // BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_SERVER_H_
