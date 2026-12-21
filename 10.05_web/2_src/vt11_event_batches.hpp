#ifndef VT11_EVENT_BATCHES_HPP
#define VT11_EVENT_BATCHES_HPP
#include "vt11_event_codec.hpp"
#include <deque>
#include <vector>
#include <cstddef>
#include <utility>
namespace vt11events {
class EventBatches {
 public:
  explicit EventBatches(size_t max_points=4096,size_t max_queued=8)
   : max_points_(max_points?max_points:1),max_queued_(max_queued?max_queued:1) {}
  void point(unsigned x,unsigned y,unsigned intensity) {
   if(x>=1024 || y>=1024 || intensity==0 || intensity>7)return;
   pending_.push_back({uint16_t(x),uint16_t(y),uint8_t(intensity)});
   if(pending_.size()>=max_points_)flush();
  }
  void flush() {
   if(pending_.empty())return;
   std::vector<uint8_t> coded=encode(pending_);
   pending_.clear();
   if(queue_.size()>=max_queued_){queue_.pop_front();++dropped_;}
   queue_.push_back(std::move(coded));
  }
  bool take(std::vector<uint8_t>& out) {
   if(queue_.empty())return false;
   out=std::move(queue_.front());queue_.pop_front();return true;
  }
  size_t dropped() const {return dropped_;}
  size_t queued() const {return queue_.size();}
 private:
  size_t max_points_,max_queued_,dropped_=0;
  std::vector<Point> pending_;
  std::deque<std::vector<uint8_t>> queue_;
};
}
#endif
