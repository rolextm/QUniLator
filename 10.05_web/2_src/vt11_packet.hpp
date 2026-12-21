#ifndef VT11_PACKET_HPP
#define VT11_PACKET_HPP
#include <cstdint>
#include <vector>
#include <stdexcept>
namespace vt11packet {
constexpr uint8_t FRAME_BEGIN=1;
constexpr uint8_t POINTS=2;
constexpr uint8_t RESUME=3;
inline void u32(std::vector<uint8_t>& v,uint32_t n) {
 for(int i=24;i>=0;i-=8)v.push_back(uint8_t(n>>i));
}
inline uint32_t get32(const std::vector<uint8_t>& v,size_t i) {
 return (uint32_t(v[i])<<24)|(uint32_t(v[i+1])<<16)|(uint32_t(v[i+2])<<8)|v[i+3];
}
inline std::vector<uint8_t> pack(uint8_t type,uint32_t generation,uint32_t sequence,const std::vector<uint8_t>& payload={}) {
 if(type<1 || type>3 || (type!=POINTS && !payload.empty()))throw std::runtime_error("invalid packet");
 std::vector<uint8_t> v={'V','T','E','2',type};
 u32(v,generation);u32(v,sequence);u32(v,uint32_t(payload.size()));
 v.insert(v.end(),payload.begin(),payload.end());return v;
}
class Receiver {
 uint32_t generation_=0,next_=0;
 bool valid_=false;
public:
 bool valid()const{return valid_;}
 void receive(const std::vector<uint8_t>& v) {
  if(v.size()<17 || v[0]!='V'||v[1]!='T'||v[2]!='E'||v[3]!='2') {valid_=false;throw std::runtime_error("header");}
  uint8_t type=v[4];uint32_t gen=get32(v,5),seq=get32(v,9),len=get32(v,13);
  if(len!=v.size()-17 || type<1 || type>3 || (type!=POINTS && len)) {valid_=false;throw std::runtime_error("length/type");}
  if(type==FRAME_BEGIN) {
   if(seq!=0 || gen<=generation_) {valid_=false;throw std::runtime_error("invalid begin");}
   generation_=gen;next_=1;valid_=true;return;
  }
  if(!valid_ || gen!=generation_ || seq!=next_) {valid_=false;throw std::runtime_error("resync required");}
  ++next_;
 }
};
}
#endif
