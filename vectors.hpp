#pragma once
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#if defined(__AVX2__)
#include <immintrin.h>
#endif
#endif
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
struct FloatField{
    size_t rows,cols;
    std::vector<double> cells;
};
inline void vector_map(const double* a,const double* b,double* out,size_t n,double scalar,const std::string& op){
    if(op!="add"&&op!="sub"&&op!="mul"&&op!="div")throw std::runtime_error("unknown floating operation");
    size_t i=0;
#if defined(__AVX2__)
    auto wide_constant=_mm256_set1_pd(scalar);
    for(;i+4<=n;i+=4){auto x=_mm256_loadu_pd(a+i),y=b?_mm256_loadu_pd(b+i):wide_constant;auto z=op=="add"?_mm256_add_pd(x,y):op=="sub"?_mm256_sub_pd(x,y):op=="mul"?_mm256_mul_pd(x,y):_mm256_div_pd(x,y);_mm256_storeu_pd(out+i,z);}
#elif defined(__aarch64__)
    auto wide_constant=vdupq_n_f64(scalar);
    for(;i+2<=n;i+=2){auto x=vld1q_f64(a+i),y=b?vld1q_f64(b+i):wide_constant;auto z=op=="add"?vaddq_f64(x,y):op=="sub"?vsubq_f64(x,y):op=="mul"?vmulq_f64(x,y):vdivq_f64(x,y);vst1q_f64(out+i,z);}
#endif
#if defined(__SSE2__) || defined(_M_X64)
    const __m128d constant=_mm_set1_pd(scalar);
    for(;i+2<=n;i+=2){
        auto x=_mm_loadu_pd(a+i),y=b?_mm_loadu_pd(b+i):constant;
        auto z=op=="add"?_mm_add_pd(x,y):op=="sub"?_mm_sub_pd(x,y):op=="mul"?_mm_mul_pd(x,y):_mm_div_pd(x,y);
        _mm_storeu_pd(out+i,z);
    }
#endif
    for(;i<n;++i){double y=b?b[i]:scalar;out[i]=op=="add"?a[i]+y:op=="sub"?a[i]-y:op=="mul"?a[i]*y:a[i]/y;}
    for(size_t j=0;j<n;++j)if(!std::isfinite(out[j]))throw std::runtime_error("nonfinite field result");
}
