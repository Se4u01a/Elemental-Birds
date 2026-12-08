module;

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

export module Firebird.EventBus;

export namespace Firebird::Domain
{
  // Thread-safe deferred event dispatcher with synchronous external unsubscribe
  // and deadlock-free self-unsubscribe from inside callbacks.
  template <class EventT, class CallbackT>
  class DeferredEventBus
  {
  public:
    [[nodiscard]] std::uint64_t Subscribe(CallbackT callback, void* userData)
    {
      if (!callback) {
        return 0;
      }
      std::scoped_lock lock{ mutex_ };
      const std::uint64_t token = ++nextToken_;
      subscribers_.push_back(Subscription{
        .token = token,
        .callback = callback,
        .userData = userData,
        .removed = false,
        .activeCalls = 0u
      });
      hasSubscribers_.store(true, std::memory_order_release);
      return token;
    }

    bool Unsubscribe(std::uint64_t token)
    {
      if (token == 0) {
        return false;
      }
      std::unique_lock lock{ mutex_ };
      std::size_t idx = FindActiveIndexLocked(token);
      if (idx == subscribers_.size()) {
        return false;
      }

      subscribers_[idx].removed = true;
      RefreshHasSubscribersLocked();

      if (subscribers_[idx].activeCalls == 0u) {
        subscribers_.erase(subscribers_.begin() + static_cast<std::ptrdiff_t>(idx));
        return true;
      }

      // Self-unsubscribe from inside an active callback: defer erasure until the callback returns.
      if (dispatching_ && dispatchThread_ == std::this_thread::get_id()) {
        return true;
      }

      // External thread: wait until all in-flight invocations of this token finish
      // so the caller may safely destroy userData immediately after Unsubscribe returns.
      cv_.wait(lock, [&]() {
        const std::size_t pos = FindAnyIndexLocked(token);
        return pos == subscribers_.size() || subscribers_[pos].activeCalls == 0u;
      });
      const std::size_t pos = FindAnyIndexLocked(token);
      if (pos != subscribers_.size() && subscribers_[pos].removed && subscribers_[pos].activeCalls == 0u) {
        subscribers_.erase(subscribers_.begin() + static_cast<std::ptrdiff_t>(pos));
      }
      return true;
    }

    void ClearSubscribers()
    {
      std::unique_lock lock{ mutex_ };
      for (auto& sub : subscribers_) {
        sub.removed = true;
      }
      hasSubscribers_.store(false, std::memory_order_release);

      if (dispatching_ && dispatchThread_ == std::this_thread::get_id()) {
        return;
      }

      cv_.wait(lock, [&]() {
        for (const auto& sub : subscribers_) {
          if (sub.activeCalls > 0u) {
            return false;
          }
        }
        return true;
      });
      subscribers_.clear();
    }

    [[nodiscard]] bool HasSubscribers() const noexcept
    {
      return hasSubscribers_.load(std::memory_order_acquire);
    }

    void Enqueue(const EventT& evt)
    {
      if (!HasSubscribers()) {
        return;
      }
      queue_.push_back(evt);
    }

    void DiscardQueued() noexcept
    {
      queue_.clear();
    }

    // Main-thread only: delivers all queued events in FIFO order without holding internal
    // locks during user callbacks, allowing safe re-entrant SDK calls and self-unsubscribe.
    void Flush()
    {
      if (queue_.empty()) {
        return;
      }
      std::vector<EventT> batch;
      batch.swap(queue_);

      if (!HasSubscribers()) {
        return;
      }

      std::vector<std::uint64_t> tokens;
      {
        std::scoped_lock lock{ mutex_ };
        tokens.reserve(subscribers_.size());
        for (const auto& sub : subscribers_) {
          if (!sub.removed && sub.callback) {
            tokens.push_back(sub.token);
          }
        }
      }
      if (tokens.empty()) {
        return;
      }

      const auto selfThread = std::this_thread::get_id();
      for (const auto& evt : batch) {
        for (const std::uint64_t token : tokens) {
          CallbackT cb{};
          void* userData{};
          {
            std::scoped_lock lock{ mutex_ };
            const std::size_t idx = FindActiveIndexLocked(token);
            if (idx == subscribers_.size() || !subscribers_[idx].callback) {
              continue;
            }
            cb = subscribers_[idx].callback;
            userData = subscribers_[idx].userData;
            ++subscribers_[idx].activeCalls;
            dispatching_ = true;
            dispatchThread_ = selfThread;
          }

          cb(&evt, userData);

          {
            std::scoped_lock lock{ mutex_ };
            const std::size_t idx = FindAnyIndexLocked(token);
            if (idx != subscribers_.size() && subscribers_[idx].activeCalls > 0u) {
              --subscribers_[idx].activeCalls;
              if (subscribers_[idx].removed && subscribers_[idx].activeCalls == 0u) {
                subscribers_.erase(subscribers_.begin() + static_cast<std::ptrdiff_t>(idx));
              }
            }
            dispatching_ = false;
            dispatchThread_ = {};
            RefreshHasSubscribersLocked();
          }
          cv_.notify_all();
        }
      }
    }

  private:
    struct Subscription
    {
      std::uint64_t token{};
      CallbackT     callback{};
      void*         userData{};
      bool          removed{ false };
      std::uint32_t activeCalls{ 0u };
    };

    [[nodiscard]] std::size_t FindActiveIndexLocked(std::uint64_t token) const noexcept
    {
      for (std::size_t i = 0; i < subscribers_.size(); ++i) {
        if (subscribers_[i].token == token && !subscribers_[i].removed) {
          return i;
        }
      }
      return subscribers_.size();
    }

    [[nodiscard]] std::size_t FindAnyIndexLocked(std::uint64_t token) const noexcept
    {
      for (std::size_t i = 0; i < subscribers_.size(); ++i) {
        if (subscribers_[i].token == token) {
          return i;
        }
      }
      return subscribers_.size();
    }

    void RefreshHasSubscribersLocked() noexcept
    {
      bool any = false;
      for (const auto& sub : subscribers_) {
        if (!sub.removed) {
          any = true;
          break;
        }
      }
      hasSubscribers_.store(any, std::memory_order_release);
    }

    mutable std::mutex         mutex_{};
    std::condition_variable    cv_{};
    std::vector<Subscription>  subscribers_{};
    std::vector<EventT>        queue_{};
    std::uint64_t              nextToken_{ 0 };
    std::atomic<bool>          hasSubscribers_{ false };
    bool                       dispatching_{ false };
    std::thread::id            dispatchThread_{};
  };
}
