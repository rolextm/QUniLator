#ifndef VT11_EVENT_CODEC_HPP
#define VT11_EVENT_CODEC_HPP
#include <cstddef>
#include <cstdint>
#include <vector>
#include <stdexcept>
namespace vt11events {
struct Point { uint16_t x,y; uint8_t intensity; };
static const int8_t dx[8]={-1,0,1,-1,1,-1,0,1};
static const int8_t dy[8]={-1,-1,-1,0,0,1,1,1};
// Encodes points as they are generated; no intermediate point list.
class Encoder {
public:
 void reserve(size_t n) { out_.reserve(n); }
 // Caller guarantees x,y < 1024 and intensity 1..7.
 void add(unsigned x,unsigned y,unsigned intensity) {
  int dir=-1;
  if(have_ && intensity==i_) {
   const int ddx=int(x)-int(x_), ddy=int(y)-int(y_);
   if(ddx>=-1 && ddx<=1 && ddy>=-1 && ddy<=1) {
    static const int8_t dirs[9]={0,1,2,3,-1,4,5,6,7};
    dir=dirs[(ddy+1)*3+ddx+1];
   }
  }
  if(dir>=0) {
   if(dir!=dir_ || run_==255) { finish(); dir_=dir; }
   ++run_;
  } else {
   finish();
   const uint8_t b[6]={0,uint8_t(x>>8),uint8_t(x),uint8_t(y>>8),uint8_t(y),uint8_t(intensity)};
   out_.insert(out_.end(),b,b+6);
  }
  x_=x; y_=y; i_=intensity; have_=true; ++count_;
 }
 // Write out the open run. Must be called before reading bytes().
 void finish() {
  if(run_>=3) { out_.push_back(9); out_.push_back(uint8_t(dir_)); out_.push_back(uint8_t(run_)); }
  else for(unsigned j=0;j<run_;j++) out_.push_back(uint8_t(dir_+1));
  run_=0;
 }
 // Append a finished chunk; it starts with an absolute point.
 void append(const Encoder &o) {
  if(!o.count_)return;
  finish();
  out_.insert(out_.end(),o.out_.begin(),o.out_.end());
  x_=o.x_; y_=o.y_; i_=o.i_; have_=true; count_+=o.count_;
 }
 const std::vector<uint8_t>& bytes() const { return out_; }
 size_t count() const { return count_; }
 bool empty() const { return !count_; }
 void clear() { out_.clear(); count_=0; run_=0; have_=false; }
private:
 std::vector<uint8_t> out_;
 size_t count_=0;
 unsigned x_=0,y_=0,i_=0,run_=0;
 int dir_=-1;
 bool have_=false;
};
inline std::vector<uint8_t> encode(const std::vector<Point>& points) {
 Encoder e; e.reserve(points.size());
 for(const Point &p:points) {
  if(p.x>=1024 || p.y>=1024 || p.intensity<1 || p.intensity>7)
   throw std::runtime_error("invalid point");
  e.add(p.x,p.y,p.intensity);
 }
 e.finish();
 return e.bytes();
}
}
#endif
