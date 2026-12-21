#ifndef VTE2_ORDERED_QUEUE_HPP
#define VTE2_ORDERED_QUEUE_HPP
#include "vt11_packet.hpp"
#include "vt11_event_codec.hpp"
#include <deque>
#include <vector>
#include <cstdint>
#include <stdexcept>
namespace vt11events {
class OrderedQueue {
public:
 explicit OrderedQueue(size_t limit=8,size_t batch=4096):limit_(limit),batch_(batch) {
  if(!limit || !batch)throw std::invalid_argument("queue limits");
 }
 void start() {
  if (valid_) {
   // Deliver all earlier points before starting a new image.
   flush();
  }
  if (!valid_) {
   // Recover only at a real START boundary.
   queue_.clear();
   pending_.clear();
   valid_=true;
  }
  ++generation_;
  sequence_=0;
  enqueue(vt11packet::pack(vt11packet::FRAME_BEGIN,generation_,sequence_++));
 }
 void resume() {
  if(!valid_)return;
  flush();
  if(valid_)enqueue(vt11packet::pack(vt11packet::RESUME,generation_,sequence_++));
 }
 void point(unsigned x,unsigned y,unsigned intensity) {
  if(!valid_ || !generation_)return;
  if(x>=1024 || y>=1024 || intensity<1 || intensity>7)return;
  pending_.push_back({uint16_t(x),uint16_t(y),uint8_t(intensity)});
  if(pending_.size()>=batch_)flush();
 }
 void points(const Point *data, size_t count) {
  if(!valid_ || !generation_ || !data)return;
  for(size_t i=0;i<count;++i) {
   const Point &p=data[i];
   if(p.x>=1024 || p.y>=1024 || p.intensity<1 || p.intensity>7)continue;
   pending_.push_back(p);
   if(pending_.size()>=batch_)flush();
   if(!valid_)break;
  }
 }
 void flush() {
  if(!valid_ || pending_.empty())return;
  auto payload=encode(pending_);
  pending_.clear();
  enqueue(vt11packet::pack(vt11packet::POINTS,generation_,sequence_++,payload));
 }
 bool take(std::vector<uint8_t>& out) {
  if(!valid_ || queue_.empty())return false;
  out=std::move(queue_.front());queue_.pop_front();return true;
 }
 bool valid()const{return valid_;}
 size_t queued()const{return queue_.size();}
 uint32_t generation()const{return generation_;}
 void invalidate() {valid_=false;queue_.clear();pending_.clear();}
private:
 void enqueue(std::vector<uint8_t> p) {
  if(queue_.size()>=limit_) {invalidate();return;}
  queue_.push_back(std::move(p));
 }
 size_t limit_,batch_;
 uint32_t generation_=0,sequence_=0;
 bool valid_=true;
 std::vector<Point> pending_;
 std::deque<std::vector<uint8_t>> queue_;
};
}
#endif
