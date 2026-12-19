#pragma once
// Native lowering of the validated rule IR. Included after Arena/CompiledRule.
#if !defined(EXA_DISABLE_NATIVE) && (defined(__x86_64__) || defined(_M_X64)) && (defined(_WIN32) || defined(__linux__))
#define EXA_NATIVE_X64 1
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#else
#define EXA_NATIVE_X64 0
#endif

#if !defined(EXA_DISABLE_NATIVE) && (defined(__aarch64__) || defined(_M_ARM64)) && (defined(_WIN32) || defined(__linux__))
#define EXA_NATIVE_ARM64 1
#if !defined(_WIN32)
#include <sys/mman.h>
#endif
#else
#define EXA_NATIVE_ARM64 0
#endif
#define EXA_NATIVE_SUPPORTED (EXA_NATIVE_X64 || EXA_NATIVE_ARM64)
// Exercise Win64 register/stack lowering from GCC on Linux when requested.
// OS virtual-memory APIs remain platform-specific.
#if defined(_WIN32) || defined(EXA_TEST_WIN64_ABI)
#define EXA_WIN64_ABI 1
#else
#define EXA_WIN64_ABI 0
#endif
#if defined(EXA_TEST_WIN64_ABI) && !defined(_WIN32) && EXA_NATIVE_X64
#define EXA_CALL __attribute__((ms_abi))
#else
#define EXA_CALL
#endif
struct NativeContext {
    Arena* arena;
    const Node* nodes;
    Id* regs;
    Id args[4]{};
    Id output[4]{};
    Id input[4]{};
    std::exception_ptr error;
    std::vector<Node>* staged=nullptr;
};
inline Id EXA_CALL native_make(NativeContext* c,Sym tag,uint32_t arity,const Id* args) noexcept {
    try{
        if(c->staged){
            Node n{tag,arity,{}};for(size_t j=0;j<arity;++j)n.args[j]=args[j];
            Id id=0x80000000u|static_cast<Id>(c->staged->size());c->staged->push_back(n);return id;
        }
        return c->arena->make_hot(tag,args,arity);
    }catch(...){c->error=std::current_exception();return NONE;}
}
inline uint32_t EXA_CALL native_equal(NativeContext* c,Id x,Id y) noexcept {
    try{return c->arena->equal(x,y)?1u:0u;}catch(...){c->error=std::current_exception();return 2;}
}
#include "arm64.hpp"
class NativeProgram {
public:
    using Entry=Id(EXA_CALL *)(NativeContext*);
    void* memory=nullptr; size_t size=0; Entry call=nullptr;
    std::shared_ptr<NativeProgram> backing;
    NativeProgram()=default;
    NativeProgram(const NativeProgram&)=delete;
    NativeProgram& operator=(const NativeProgram&)=delete;
    ~NativeProgram(){
#if EXA_NATIVE_SUPPORTED
        if(memory){
#if defined(_WIN32)
            VirtualFree(memory,0,MEM_RELEASE);
#else
            munmap(memory,size);
#endif
        }
#endif
    }
    static bool supported(){
#if EXA_NATIVE_SUPPORTED
        Node n{17,3,{}};uint32_t header=0;std::memcpy(&header,&n,4);
        return sizeof(Node)==20&&offsetof(Node,args)==4&&header==(17u|(3u<<29));
#else
        return false;
#endif
    }
    static std::unique_ptr<NativeProgram> compile(const CompiledRule& rule,bool projected){
        return compile_many({&rule},projected,false);
    }
    static std::unique_ptr<NativeProgram> compile_many(const std::vector<const CompiledRule*>& rules,bool projected,bool group){
        auto bytes=emit_many(rules,projected,group);
        if(bytes.empty())return {};
        auto result=std::make_unique<NativeProgram>();
        if(!allocate(*result,bytes.size()))return {};
        std::memcpy(result->memory,bytes.data(),bytes.size());
        if(!seal(*result))return {};
        result->call=reinterpret_cast<Entry>(result->memory);return result;
    }
    static std::vector<uint8_t> emit_many(const std::vector<const CompiledRule*>& rules,bool projected,bool group){
#if EXA_NATIVE_X64
        if(!supported())return {};
        struct Writer {
            std::vector<uint8_t> bytes;std::vector<size_t> fails,fatal;
            void b(std::initializer_list<uint8_t> x){bytes.insert(bytes.end(),x.begin(),x.end());}
            void u32(uint32_t x){for(unsigned i=0;i<4;++i)bytes.push_back(uint8_t(x>>(8*i)));}
            void u64(uint64_t x){for(unsigned i=0;i<8;++i)bytes.push_back(uint8_t(x>>(8*i)));}
            void branch(uint8_t cc,bool error=false){b({0x0f,cc});(error?fatal:fails).push_back(bytes.size());u32(0);}
            void load(std::initializer_list<uint8_t> opcode,uint16_t reg){b(opcode);u32(uint32_t(reg)*4);}
            void store(uint16_t reg){load({0x41,0x89,0x85},reg);}
            void ctx_arg(){
#if EXA_WIN64_ABI
                b({0x4c,0x89,0xe1}); // rcx = r12
#else
                b({0x4c,0x89,0xe7}); // rdi = r12
#endif
            }
            void invoke(uint64_t address){b({0x48,0xb8});u64(address);b({0xff,0xd0});}
            void epilogue(){b({0x48,0x83,0xc4,0x20,0x41,0x5e,0x41,0x5d,0x41,0x5c,0xc3});}
            void patch(std::vector<size_t>& list,size_t target){
                for(size_t p:list){uint32_t delta=static_cast<uint32_t>(target-(p+4));for(unsigned i=0;i<4;++i)bytes[p+i]=uint8_t(delta>>(8*i));}
                list.clear();
            }
            void finish(){size_t fail=bytes.size();b({0xb8});u32(NONE);epilogue();patch(fails,fail);patch(fatal,fail);}
        } w;
        // ENDBR64 (safe NOP on older x64). Preserve nonvolatile registers;
        // 32-byte aligned call area accommodates Win64 shadow space too.
        w.b({0xf3,0x0f,0x1e,0xfa,0x41,0x54,0x41,0x55,0x41,0x56,0x48,0x83,0xec,0x20});
#if EXA_WIN64_ABI
        w.b({0x49,0x89,0xcc}); // r12 = rcx
#else
        w.b({0x49,0x89,0xfc}); // r12 = rdi
#endif
        w.b({0x4d,0x8b,0xac,0x24});w.u32(offsetof(NativeContext,regs)); // r13
        w.b({0x4d,0x8b,0xb4,0x24});w.u32(offsetof(NativeContext,nodes)); // r14
        for(const auto* rp:rules){
        const auto& rule=*rp;
        if(group){
            const auto& first=rule.tests.front();
            for(size_t j=0;j<first.arity;++j){
                w.b({0x41,0x8b,0x84,0x24});w.u32(uint32_t(offsetof(NativeContext,input)+j*4));w.store(uint16_t(first.other+j));
            }
        }
        for(size_t i=projected?1:0;i<rule.tests.size();++i){
            const auto& t=rule.tests[i];
            if(t.op==MatchOp::Equal){
                w.ctx_arg();
#if EXA_WIN64_ABI
                w.load({0x41,0x8b,0x95},t.src); // edx
                w.load({0x45,0x8b,0x85},t.other); // r8d
#else
                w.load({0x41,0x8b,0xb5},t.src); // esi
                w.load({0x41,0x8b,0x95},t.other); // edx
#endif
                w.invoke(reinterpret_cast<uintptr_t>(&native_equal));w.b({0x83,0xf8,0x02});w.branch(0x84,true);w.b({0x85,0xc0});w.branch(0x84);continue;
            }
            // rax = node base + handle * 20. Node header is tag | arity<<29.
            w.load({0x41,0x8b,0x85},t.src);
            w.b({0x48,0x8d,0x04,0x80,0x49,0x8d,0x04,0x86});
            w.b({0x81,0x38});w.u32(t.tag|(uint32_t(t.arity)<<29));w.branch(0x85);
            for(unsigned j=0;j<t.arity;++j){
                w.b({0x8b,0x48,uint8_t(4+j*4)});w.load({0x41,0x89,0x8d},uint16_t(t.other+j));
            }
        }
        size_t last=rule.builds.size()-(projected?1u:0u);
        for(size_t i=0;i<last;++i){
            const auto& b=rule.builds[i];
            if(b.constant!=NONE){w.b({0xb8});w.u32(b.constant);w.store(b.dest);continue;}
            for(size_t j=0;j<b.arity;++j){
                w.load({0x41,0x8b,0x85},b.args[j]);w.b({0x41,0x89,0x84,0x24});w.u32(uint32_t(offsetof(NativeContext,args)+j*4));
            }
            w.ctx_arg();
#if EXA_WIN64_ABI
            w.b({0xba});w.u32(b.tag);w.b({0x41,0xb8});w.u32(b.arity);w.b({0x4d,0x8d,0x8c,0x24});w.u32(offsetof(NativeContext,args));
#else
            w.b({0xbe});w.u32(b.tag);w.b({0xba});w.u32(b.arity);w.b({0x49,0x8d,0x8c,0x24});w.u32(offsetof(NativeContext,args));
#endif
            w.invoke(reinterpret_cast<uintptr_t>(&native_make));w.b({0x83,0xf8,0xff});w.branch(0x84,true);w.store(b.dest);
        }
        if(projected){
            const auto& b=rule.builds.back();
            for(size_t i=0;i<b.arity;++i){
                w.load({0x41,0x8b,0x85},b.args[i]);w.b({0x41,0x89,0x84,0x24});w.u32(uint32_t(offsetof(NativeContext,output)+i*4));
            }
            w.b({0x31,0xc0});
        }else w.load({0x41,0x8b,0x85},rule.result);
        w.epilogue();w.patch(w.fails,w.bytes.size());
        }
        w.finish();
        return std::move(w.bytes);
#elif EXA_NATIVE_ARM64
        if(!supported())return {};
        return Arm64Emitter::emit_many(rules,projected,group);
#else
        (void)rules;(void)projected;(void)group;return {};
#endif
    }
    static bool allocate(NativeProgram& result,size_t size){
        result.size=size;
#if EXA_NATIVE_SUPPORTED
#if defined(_WIN32)
        result.memory=VirtualAlloc(nullptr,size,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        return result.memory!=nullptr;
#else
        result.memory=mmap(nullptr,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        if(result.memory==MAP_FAILED){result.memory=nullptr;return false;}
        return true;
#endif
#else
        return false;
#endif
    }
    static bool seal(NativeProgram& result){
#if EXA_NATIVE_SUPPORTED
#if defined(_WIN32)
        DWORD old=0;if(!VirtualProtect(result.memory,result.size,PAGE_EXECUTE_READ,&old))return false;
        return FlushInstructionCache(GetCurrentProcess(),result.memory,result.size)!=0;
#else
        if(mprotect(result.memory,result.size,PROT_READ|PROT_EXEC)!=0)return false;
        __builtin___clear_cache(static_cast<char*>(result.memory),static_cast<char*>(result.memory)+result.size);
        return true;
#endif
#else
        (void)result;return false;
#endif
    }
    // Seal all generated chunks in one W^X mapping, reducing syscalls,
    // page waste and serialization in concurrent virtual-memory APIs.
    static std::vector<std::unique_ptr<NativeProgram>> install_batch(const std::vector<std::vector<uint8_t>>& code){
        std::vector<std::unique_ptr<NativeProgram>> out(code.size());
        size_t total=0;std::vector<size_t> offsets(code.size());
        for(size_t i=0;i<code.size();++i){
            offsets[i]=total;total+=(code[i].size()+15)&~size_t(15);
        }
        if(!total)return out;
        auto owner=std::make_shared<NativeProgram>();
        if(!allocate(*owner,total))return out;
        auto* base=static_cast<uint8_t*>(owner->memory);
        for(size_t i=0;i<code.size();++i)if(!code[i].empty())std::memcpy(base+offsets[i],code[i].data(),code[i].size());
        if(!seal(*owner))return out;
        for(size_t i=0;i<code.size();++i)if(!code[i].empty()){
            auto program=std::make_unique<NativeProgram>();program->size=code[i].size();
            program->backing=owner;program->call=reinterpret_cast<Entry>(base+offsets[i]);out[i]=std::move(program);
        }
        return out;
    }
};
