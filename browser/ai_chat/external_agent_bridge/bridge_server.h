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

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/threading/sequence_bound.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/unguessable_token.h"
#include "brave/browser/ai_chat/external_agent_bridge/bridge_protocol.h"
#include "components/tabs/public/tab_interface.h"

class Profile;

namespace ai_chat {
class ExternalAgentTaskRegistry;
}  // namespace ai_chat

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

 private:
  struct Session;
  struct Connection;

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
  void HandleSpaceSetAction(int connection_id, const Request& request);
  void HandleSpaceStatus(int connection_id, const Request& request);
  void HandleSpaceFinish(int connection_id, const Request& request);
  void HandleSessionClose(int connection_id, const Request& request);

  void OnConsentAnswer(int connection_id,
                       int request_id,
                       uint64_t generation,
                       std::string origin,
                       std::string name,
                       bool allow);
  void OnConsentTimeout(int connection_id, uint64_t generation);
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

  raw_ptr<Profile> profile_;
  raw_ptr<ExternalAgentTaskRegistry> registry_;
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
  base::WeakPtrFactory<BridgeServer> weak_factory_{this};
};

}  // namespace ai_chat::external_agent_bridge

#endif  // BRAVE_BROWSER_AI_CHAT_EXTERNAL_AGENT_BRIDGE_BRIDGE_SERVER_H_
