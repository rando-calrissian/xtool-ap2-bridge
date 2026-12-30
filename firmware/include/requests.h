// SPDX-License-Identifier: GPL-3.0-or-later
// Who wants what from the fan. Each machine (or Home Assistant, or the web page)
// has its own request, and the highest level asked for wins. Plain C++, so it can
// be tested on a PC (see test/test_requests.cpp).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "ap2_protocol.h"

struct Request {
  std::string source;
  int level = 0;           // 1-4 or ap2::AUTO. A source that wants "off" has no request.
  bool endsSet = false;    // released at `ends` (run-on time)
  uint32_t ends = 0;
  bool leaseSet = false;   // released at `lease` unless refreshed
  uint32_t lease = 0;
};

class Requests {
 public:
  static const size_t MAX = 12;

  static bool validName(const std::string &name) {
    if (name.empty() || name.size() > 20) return false;
    for (unsigned char c : name)
      if (!isalnum(c) && c != '_' && c != '-') return false;
    return true;
  }

  // Sets what a source wants, replacing its earlier request and any run-on.
  // Level 0 releases it. ttl and endsIn are in ms, 0 for none. False if full.
  bool set(const std::string &source, int level, uint32_t now, uint32_t ttl = 0, uint32_t endsIn = 0) {
    if (level == 0) {
      release(source);
      return true;
    }
    Request *r = find(source);
    if (!r) {
      if (list_.size() >= MAX) return false;
      list_.push_back({});
      r = &list_.back();
      r->source = source;
    }
    r->level = level;
    r->endsSet = endsIn > 0;
    r->ends = now + endsIn;
    r->leaseSet = ttl > 0;
    r->lease = now + ttl;
    return true;
  }

  // Keeps an existing, unchanged request alive. False if there is none like it,
  // for example because this board restarted.
  bool refresh(const std::string &source, int level, uint32_t now, uint32_t ttl) {
    Request *r = find(source);
    if (!r || r->level != level || r->endsSet) return false;
    r->leaseSet = ttl > 0;
    r->lease = now + ttl;
    return true;
  }

  // Releases a source after a delay. The machine may be switched off meanwhile, so
  // its lease no longer counts. A source without a request takes over `running`,
  // the level the fan is at, so a fan started elsewhere can be given a run-on too.
  bool releaseLater(const std::string &source, uint32_t now, uint32_t delay, int running) {
    Request *r = find(source);
    if (!r) return running == 0 || set(source, running, now, 0, delay);
    r->endsSet = true;
    r->ends = now + delay;
    r->leaseSet = false;
    return true;
  }

  bool release(const std::string &source) {
    for (size_t i = 0; i < list_.size(); i++)
      if (list_[i].source == source) {
        list_.erase(list_.begin() + i);
        return true;
      }
    return false;
  }

  void clear() { list_.clear(); }

  // Drops requests whose time is up. True if any were.
  bool expire(uint32_t now) {
    return dropIf([now](const Request &r) {
      return (r.endsSet && past(r.ends, now)) || (r.leaseSet && past(r.lease, now));
    });
  }

  // Drops "on" requests that nothing is keeping alive.
  bool dropUnattended() {
    return dropIf([](const Request &r) { return !r.leaseSet; });
  }

  // The highest level anyone wants. Auto only counts when nobody names a level.
  int effective() const {
    int best = 0;
    bool wantsAuto = false;
    for (const Request &r : list_) {
      if (r.level == ap2::AUTO) wantsAuto = true;
      else if (r.level > best) best = r.level;
    }
    return best > 0 ? best : wantsAuto ? ap2::AUTO : 0;
  }

  bool has(const std::string &source) { return find(source) != nullptr; }
  const std::vector<Request> &all() const { return list_; }

 private:
  static bool past(uint32_t when, uint32_t now) { return (int32_t)(now - when) >= 0; }

  Request *find(const std::string &source) {
    for (Request &r : list_)
      if (r.source == source) return &r;
    return nullptr;
  }

  template <typename F> bool dropIf(F test) {
    bool any = false;
    for (size_t i = list_.size(); i-- > 0;)
      if (test(list_[i])) {
        list_.erase(list_.begin() + i);
        any = true;
      }
    return any;
  }

  std::vector<Request> list_;
};
