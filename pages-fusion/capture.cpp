#include "onyx/kernels/fused_pipeline.cuh"
#include <array>
#include <iostream>
#include <cstdint>
#include <stdexcept>

namespace onyx::kernels {
template <typename K,typename V> void launch_fused_filter_project_sum(
 const K*,K,CompareOp,const V*,const V*,size_t,double*,uint64_t*,cudaStream_t);
template <typename T> void launch_filter_column(
 const T*,const uint8_t*,size_t,T,CompareOp,uint32_t*,uint32_t*,cudaStream_t);
}
int main(){
 using namespace onyx::kernels;
 constexpr size_t n=65;
 std::array<int32_t,n> key{},a{},b{};
 for(size_t i=0;i<n;++i){key[i]=int(i%7)-3;a[i]=int(i%11)-5;b[i]=int(i%5)+1;}
 std::cout<<"{\"rows\":[";
 for(size_t i=0;i<n;++i){if(i)std::cout<<',';std::cout<<'['<<key[i]<<','<<a[i]<<','<<b[i]<<']';}
 std::cout<<"],\"cases\":[";
 bool comma=false;
 for(int op=0;op<6;++op)for(int threshold=-2;threshold<=2;threshold+=2)for(int product=0;product<2;++product){
  double sum=-123;uint64_t count=999;std::array<uint32_t,n> ids{};uint32_t filtered=0;
  launch_fused_filter_project_sum<int32_t,int32_t>(key.data(),threshold,static_cast<CompareOp>(op),a.data(),product?b.data():nullptr,n,&sum,&count,nullptr);
  launch_filter_column<int32_t>(key.data(),nullptr,n,threshold,static_cast<CompareOp>(op),ids.data(),&filtered,nullptr);
  if(count!=filtered)throw std::runtime_error("native count mismatch");
  if(comma)std::cout<<',';comma=true;
  std::cout<<"{\"op\":"<<op<<",\"threshold\":"<<threshold<<",\"product\":"<<product<<",\"count\":"<<count<<",\"sum\":"<<sum<<",\"ids\":[";
  for(size_t i=0;i<filtered;++i){if(i)std::cout<<',';std::cout<<ids[i];}
  std::cout<<"]}";
 }
 std::cout<<"]}\n";
}
