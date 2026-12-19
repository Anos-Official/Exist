#pragma once
inline Id simulate_arm64(const std::vector<uint8_t>& bytes,NativeContext& ctx){
    std::array<uint64_t,32> r{};r[0]=reinterpret_cast<uintptr_t>(&ctx);
    bool zero=false;size_t pc=0,steps=0;
    while(pc*4<bytes.size()&&++steps<100000){
        uint32_t i=0;std::memcpy(&i,bytes.data()+pc*4,4);size_t here=pc++;
        auto reg=i&31,base=(i>>5)&31;
        if(i==0xa9bf7bf3u||i==0xa8c17bf3u)continue;
        if(i==0xaa0003f3u){r[19]=r[0];continue;}
        if(i==0xaa1303e0u){r[0]=r[19];continue;}
        if(i==0xd65f03c0u)return static_cast<Id>(r[0]);
        if(i==0xd63f0200u){
            auto* c=reinterpret_cast<NativeContext*>(r[0]);
            if(r[16]==reinterpret_cast<uintptr_t>(&arm_test))r[0]=arm_test(c,uint32_t(r[1]),uint32_t(r[2]),uint32_t(r[3]));
            else if(r[16]==reinterpret_cast<uintptr_t>(&arm_eq))r[0]=arm_eq(c,uint32_t(r[1]),uint32_t(r[2]));
            else if(r[16]==reinterpret_cast<uintptr_t>(&arm_build))r[0]=arm_build(c,uint32_t(r[1]),uint32_t(r[2]),r[3]);
            else throw std::runtime_error("unknown ARM helper");
            continue;
        }
        if((i&0x7f800000u)==0x52800000u||(i&0x7f800000u)==0x72800000u){
            unsigned sh=((i>>21)&3)*16;uint64_t value=uint64_t((i>>5)&65535)<<sh;
            if((i&0x7f800000u)==0x52800000u)r[reg]=value;else r[reg]=(r[reg]&~(uint64_t(65535)<<sh))|value;
            if(!(i>>31))r[reg]=uint32_t(r[reg]);
            continue;
        }
        auto mem=i&0xffc00000u;
        if(mem==0xb9400000u||mem==0xb9000000u||mem==0xf9400000u){
            size_t n=mem==0xf9400000u?8:4;auto address=reinterpret_cast<void*>(r[base]+((i>>10)&4095u)*n);
            if(mem==0xb9000000u){uint32_t value=uint32_t(r[reg]);std::memcpy(address,&value,4);}
            else{r[reg]=0;std::memcpy(&r[reg],address,n);}continue;
        }
        if((i&0xffc003ffu)==0x7100001fu){zero=uint32_t(r[0])==((i>>10)&4095);continue;}
        if(i==0x3100041fu){zero=uint32_t(r[0])+1u==0;continue;}
        if((i&0xff00001fu)==0x34000000u||(i&0xff00001fu)==0x54000000u){
            bool take=(i&0xff000000u)==0x34000000u?uint32_t(r[0])==0:zero;
            if(take){int32_t delta=static_cast<int32_t>((i>>5)&0x7ffff);if(delta&0x40000)delta-=0x80000;pc=static_cast<size_t>(static_cast<int64_t>(here)+delta);}
            continue;
        }
        throw std::runtime_error("unknown emitted ARM instruction");
    }
    throw std::runtime_error("ARM simulator budget");
}
