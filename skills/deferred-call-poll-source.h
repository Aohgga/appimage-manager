#pragma once

#include "core/deferred_call.h"
#include "core/poll_source.h"

#include <poll.h>
#include <vector>

// 驱动 DeferredCall 的轮询源。没有它，弹层里条目激活（ContextMenuPopup 的
// deferActivation）永远不会执行：弹层能打开、能 hover，但点击没有任何反应。
//
// 接入方式（Application::run）：
//   DeferredCallPollSource deferredCalls;
//   MainLoop loop(connection, {&textureCache, &timerSource, &deferredCalls}, ...);
class DeferredCallPollSource final : public PollSource {
public:
  void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override {
    if (startIdx < fds.size() && (fds[startIdx].revents & (POLLIN | POLLERR | POLLHUP)) != 0) {
      DeferredCall::drainWakeFd();
    }

    auto pending = DeferredCall::takePending();
    for (auto& fn : pending) {
      if (fn) {
        fn();
      }
    }
  }

private:
  void doAddPollFds(std::vector<pollfd>& fds) override {
    const int fd = DeferredCall::wakeFd();
    if (fd >= 0) {
      fds.push_back({.fd = fd, .events = POLLIN, .revents = 0});
    }
  }
};
