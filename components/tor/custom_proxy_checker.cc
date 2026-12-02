/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/components/tor/custom_proxy_checker.h"

#include <array>
#include <cstdint>
#include <utility>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "net/base/address_list.h"
#include "net/base/io_buffer.h"
#include "net/base/net_errors.h"
#include "net/base/network_handle.h"
#include "net/log/net_log.h"
#include "net/log/net_log_source.h"
#include "net/socket/tcp_client_socket.h"
#include "net/traffic_annotation/network_traffic_annotation.h"

namespace tor {

namespace {

constexpr net::NetworkTrafficAnnotationTag kCustomProxyCheckAnnotation =
    net::DefineNetworkTrafficAnnotation("tor_custom_proxy_check", R"(
    semantics {
      sender: "Private browsing with Tor"
      description:
        "Checks that the Tor proxy the user configured for Private Windows "
        "with Tor is reachable, by completing the SOCKS5 method negotiation "
        "with it. Nothing is sent through the proxy."
      trigger:
        "When the user opens a Private Window with Tor while a custom Tor "
        "proxy is set."
      data: "The SOCKS5 greeting: protocol version and authentication methods."
      destination: OTHER
      destination_other:
        "The Tor SOCKS5 proxy the user set for Private Windows with Tor, on "
        "the loopback or local network."
    }
    policy {
      cookies_allowed: NO
      setting:
        "Clear the custom Tor proxy in the Tor section of "
        "brave://settings/privacy."
      policy_exception_justification: "Not implemented."
    })");

constexpr uint8_t kSocks5Version = 0x05;
constexpr uint8_t kUsernamePassword = 0x02;

// Version, number of methods, then the methods.
constexpr std::array<uint8_t, 3> kGreeting = {kSocks5Version, 0x01,
                                              kUsernamePassword};
// Version, then the method the proxy chose.
constexpr size_t kGreetingReplySize = 2;

}  // namespace

CustomProxyChecker::CustomProxyChecker(const net::IPEndPoint& endpoint)
    : endpoint_(endpoint) {
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

CustomProxyChecker::~CustomProxyChecker() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void CustomProxyChecker::Check(ResultCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!callback_);
  CHECK(!socket_);
  callback_ = std::move(callback);

  timeout_.Start(FROM_HERE, kTimeout,
                 base::BindOnce(&CustomProxyChecker::Finish,
                                base::Unretained(this), false));

  socket_ = std::make_unique<net::TCPClientSocket>(
      net::AddressList(endpoint_), nullptr, nullptr, net::NetLog::Get(),
      net::NetLogSource(), net::handles::kInvalidNetworkHandle);
  const int rv = socket_->Connect(base::BindOnce(
      &CustomProxyChecker::OnConnected, weak_ptr_factory_.GetWeakPtr()));
  if (rv != net::ERR_IO_PENDING) {
    OnConnected(rv);
  }
}

void CustomProxyChecker::OnConnected(int rv) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (rv != net::OK) {
    Finish(false);
    return;
  }
  write_buffer_ = base::MakeRefCounted<net::DrainableIOBuffer>(
      base::MakeRefCounted<net::VectorIOBuffer>(kGreeting), kGreeting.size());
  DoWrite();
}

void CustomProxyChecker::DoWrite() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const int rv =
      socket_->Write(write_buffer_.get(), write_buffer_->BytesRemaining(),
                     base::BindOnce(&CustomProxyChecker::OnWritten,
                                    weak_ptr_factory_.GetWeakPtr()),
                     kCustomProxyCheckAnnotation);
  if (rv != net::ERR_IO_PENDING) {
    OnWritten(rv);
  }
}

void CustomProxyChecker::OnWritten(int rv) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (rv <= 0) {
    Finish(false);
    return;
  }
  write_buffer_->DidConsume(rv);
  if (write_buffer_->BytesRemaining() > 0) {
    DoWrite();
    return;
  }
  read_base_ = base::MakeRefCounted<net::IOBufferWithSize>(kGreetingReplySize);
  read_buffer_ = base::MakeRefCounted<net::DrainableIOBuffer>(
      read_base_, kGreetingReplySize);
  DoRead();
}

void CustomProxyChecker::DoRead() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const int rv =
      socket_->Read(read_buffer_.get(), read_buffer_->BytesRemaining(),
                    base::BindOnce(&CustomProxyChecker::OnRead,
                                   weak_ptr_factory_.GetWeakPtr()));
  if (rv != net::ERR_IO_PENDING) {
    OnRead(rv);
  }
}

void CustomProxyChecker::OnRead(int rv) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (rv <= 0) {
    Finish(false);
    return;
  }
  read_buffer_->DidConsume(rv);
  if (read_buffer_->BytesRemaining() > 0) {
    DoRead();
    return;
  }
  const base::span<const uint8_t> reply = read_base_->span();
  Finish(reply[0] == kSocks5Version && reply[1] == kUsernamePassword);
}

void CustomProxyChecker::Finish(bool success) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!callback_) {
    return;
  }
  timeout_.Stop();
  weak_ptr_factory_.InvalidateWeakPtrs();
  socket_.reset();
  std::move(callback_).Run(success);
}

}  // namespace tor
