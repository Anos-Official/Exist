#include <vector>
#include <string>
#include <cmath>
#include <stdexcept>
#include <chrono>
#include <algorithm>
#include <iostream>
#include "vectors.hpp"
int main(){
  const size_t n=1000000;
  std::vector<double> a(n),b(n),out(n);
  for(size_t i=0;i<n;++i){a[i]=(i%101)*.25;b[i]=1+(i%53)*.25;}
  for(const std::string op:{"add","sub","mul","div"}){
    std::vector<double> samples;double checksum=0;
    for(int r=0;r<7;++r){
      auto start=std::chrono::steady_clock::now();
      for(int t=0;t<10;++t)vector_map(a.data(),b.data(),out.data(),n,0,op);
      auto end=std::chrono::steady_clock::now();
      samples.push_back(std::chrono::duration<double,std::milli>(end-start).count()/10);
      checksum=0;for(auto x:out)checksum+=x;
    }
    std::sort(samples.begin(),samples.end());std::cout<<op<<" "<<samples[3]<<" ms checksum "<<checksum<<"\n";
  }
}
