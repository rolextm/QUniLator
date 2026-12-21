#ifndef VT11_EVENT_CODEC_HPP
#define VT11_EVENT_CODEC_HPP
#include <cstdint>
#include <vector>
#include <stdexcept>
namespace vt11events {
struct Point { uint16_t x,y; uint8_t intensity; };
static const int8_t dx[8]={-1,0,1,-1,1,-1,0,1};
static const int8_t dy[8]={-1,-1,-1,0,0,1,1,1};
inline std::vector<uint8_t> encode(const std::vector<Point>& points) {
 std::vector<uint8_t> out;
 out.reserve(points.size());
 Point prev={0,0,0}; bool have=false;
 for(size_t i=0;i<points.size();) {
  Point p=points[i];
  if(p.x>=1024 || p.y>=1024 || p.intensity<1 || p.intensity>7)
   throw std::runtime_error("invalid point");
  int dir=-1;
  if(have && p.intensity==prev.intensity)
   for(int d=0;d<8;d++)
    if(int(p.x)-int(prev.x)==dx[d] && int(p.y)-int(prev.y)==dy[d]) {dir=d;break;}
  if(dir<0) {
   out.push_back(0);out.push_back(p.x>>8);out.push_back(p.x&255);
   out.push_back(p.y>>8);out.push_back(p.y&255);out.push_back(p.intensity);
   prev=p;have=true;i++;continue;
  }
  size_t count=1;
  while(count<255 && i+count<points.size()) {
   Point q=points[i+count];
   if(q.intensity!=p.intensity || int(q.x)-int(prev.x)!=int(dx[dir])*(int(count)+1)
      || int(q.y)-int(prev.y)!=int(dy[dir])*(int(count)+1))break;
   count++;
  }
  if(count>=3) {out.push_back(9);out.push_back(uint8_t(dir));out.push_back(uint8_t(count));}
  else for(size_t j=0;j<count;j++)out.push_back(uint8_t(dir+1));
  prev=points[i+count-1];have=true;i+=count;
 }
 return out;
}
}
#endif
