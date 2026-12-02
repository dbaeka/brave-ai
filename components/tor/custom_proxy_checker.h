/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_COMPONENTS_TOR_CUSTOM_PROXY_CHECKER_H_
#define BRAVE_COMPONENTS_TOR_CUSTOM_PROXY_CHECKER_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "net/base/ip_endpoint.h"

namespace net {
class DrainableIOBuffer;
class IOBufferWithSize;
class TCPClientSocket;
}  // namespace net

namespace tor {

// Checks that a SOCKS5 proxy is up: connects to it and completes the SOCKS5
// method negotiation (RFC 1928, section 3), offering only username/password
// authentication (RFC 1929). Tor windows send per-site credentials with every
// request, and Tor builds a separate circuit for each set, so a proxy that
// refuses the method can't serve them. Nothing is sent through the proxy.
//
// Lives on the IO thread; own it with base::SequenceBound.
class CustomProxyChecker {
 public:
  using ResultCallback = base::OnceCallback<void(bool success)>;

  // How long the whole check may take before it fails.
  static constexpr base::TimeDelta kTimeout = base::Seconds(10);

  explicit CustomProxyChecker(const net::IPEndPoint& endpoint);
  CustomProxyChecker(const CustomProxyChecker&) = delete;
  CustomProxyChecker& operator=(const CustomProxyChecker&) = delete;
  ~CustomProxyChecker();

  // Runs `callback` once, with true if the proxy accepted username/password
  // authentication. Call at most once.
  void Check(ResultCallback callback);

 private:
  void OnConnected(int rv);
  void DoWrite();
  void OnWritten(int rv);
  void DoRead();
  void OnRead(int rv);
  void Finish(bool success);

  const net::IPEndPoint endpoint_;
  ResultCallback callback_;
  std::unique_ptr<net::TCPClientSocket> socket_;
  scoped_refptr<net::DrainableIOBuffer> write_buffer_;
  // `read_buffer_` drains `read_base_`, which keeps the whole reply.
  scoped_refptr<net::IOBufferWithSize> read_base_;
  scoped_refptr<net::DrainableIOBuffer> read_buffer_;
  base::OneShotTimer timeout_;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<CustomProxyChecker> weak_ptr_factory_{this};
};

}  // namespace tor

#endif  // BRAVE_COMPONENTS_TOR_CUSTOM_PROXY_CHECKER_H_
