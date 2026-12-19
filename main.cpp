#include <array>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <iomanip>
#include <fstream>
#include <cctype>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <memory>
#include <exception>
#include <cstring>
#include <cstddef>
#include <functional>
#include <deque>
#include <set>
#include <queue>
#include <limits>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <variant>
#include <map>
#include <filesystem>
#include <sstream>
#include <cmath>
#include <future>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#endif
inline double parse_float(const std::string& text){
    size_t i=0;if(i<text.size()&&(text[i]=='+'||text[i]=='-'))++i;
    bool digit=false,nonzero=false;
    auto digits=[&](){while(i<text.size()&&text[i]>='0'&&text[i]<='9'){digit=true;nonzero|=text[i]!='0';++i;}};
    digits();if(i<text.size()&&text[i]=='.'){++i;digits();}
    if(!digit)throw std::runtime_error("invalid float literal");
    if(i<text.size()&&(text[i]=='e'||text[i]=='E')){++i;if(i<text.size()&&(text[i]=='+'||text[i]=='-'))++i;size_t start=i;while(i<text.size()&&text[i]>='0'&&text[i]<='9')++i;if(i==start)throw std::runtime_error("invalid float exponent");}
    if(i!=text.size())throw std::runtime_error("invalid float literal");
    char* end=nullptr;double value=std::strtod(text.c_str(),&end);
    if(end!=text.c_str()+text.size()||!std::isfinite(value)||(value==0&&nonzero))throw std::runtime_error("float literal out of range");
    return value;
}
using Id=uint32_t; using Sym=uint32_t;
constexpr Id NONE=UINT32_MAX;
constexpr Sym TAG_FREE=(1u<<29)-1;
struct Node { uint32_t tag:29; uint32_t arity:3; std::array<Id,4> args{}; };
static_assert(sizeof(Node)==20,"compact node layout expected");
struct Arena {
    std::vector<Node> nodes;
    std::vector<Id> free_ids;
    std::vector<uint8_t> ages;size_t node_limit=1000000,collections=0,minor_collections=0;
    // Hot unary/binary immutable records share an exact bounded cache.
    // Only generated native rules use this path; normal constructors preserve
    // separate handles for the diagnostic/reference backend.
    std::array<Id,256> hot_records{};
    size_t record_hits=0;
    Arena(){hot_records.fill(NONE);}
    std::unordered_map<std::string,Sym> names;
    std::vector<std::string> labels;
    std::unordered_map<Sym,Id> atoms;
    std::vector<Id> atom_ids;
    std::vector<uint8_t> scalar_flags;
    std::vector<uint8_t> gc_marked;
    std::vector<Id> gc_work;
    // Unboxed leaves use the existing 16-byte payload area (arity zero).
    // A canonical distinct tag preserves matching and JIT equality semantics.
    std::unordered_map<Sym,uint64_t> scalar_bits;
    static std::string scalar_label(const std::string& text,uint64_t& bits){
        if(text.rfind("I64.",0)==0){
            size_t used=0;auto tail=text.substr(4);int64_t n=std::stoll(tail,&used);
            if(used!=tail.size())throw std::runtime_error("invalid I64 literal");
            std::memcpy(&bits,&n,8);return "I64."+std::to_string(n);
        }
        if(text.rfind("F64.",0)==0){
            auto tail=text.substr(4);double n=parse_float(tail);
            if(n==0)n=0;
            std::memcpy(&bits,&n,8);
            std::ostringstream out;out<<"F64."<<std::setprecision(std::numeric_limits<double>::max_digits10)<<n;return out.str();
        }
        if(text=="B1.true"||text=="B1.false"){bits=text=="B1.true";return text;}
        throw std::runtime_error("invalid scalar literal");
    }
    static bool scalar_name(const std::string& text){return text.rfind("I64.",0)==0||text.rfind("F64.",0)==0||text.rfind("B1.",0)==0;}

    Sym symbol(const std::string& original) {
        if(auto i=names.find(original);i!=names.end()) return i->second;
        uint64_t bits=0;bool typed=scalar_name(original);std::string name=typed?scalar_label(original,bits):original;
        if(auto i=names.find(name);i!=names.end())return i->second;
        if(labels.size()>=TAG_FREE) throw std::runtime_error("symbol limit");
        Sym s=static_cast<Sym>(labels.size());labels.push_back(name);names.emplace(name,s);atom_ids.push_back(NONE);scalar_flags.push_back(typed);if(typed)scalar_bits.emplace(s,bits);return s;
    }
    bool valid(Id id) const {return id<nodes.size() && nodes[id].tag!=TAG_FREE;}
    // Internal validated constructor: bytecode/JIT can supply known valid symbol,
    // arity and child IDs, avoiding repeated checks for every construction.
    Id make_known(Sym s,const Id* args,size_t count) {
        if(!count&&atom_ids[s]!=NONE)return atom_ids[s];
        if(live()>=node_limit)throw std::runtime_error("arena node budget exhausted");
        Node n{s,static_cast<uint32_t>(count),{}};
        if(scalar_flags[s]){
            auto it=scalar_bits.find(s);
            if(count)throw std::runtime_error("unboxed scalar cannot have children");
            n.args[0]=static_cast<uint32_t>(it->second);n.args[1]=static_cast<uint32_t>(it->second>>32);
        }
        for(size_t i=0;i<count;++i)n.args[i]=args[i];
        Id id;
        if(!free_ids.empty()){id=free_ids.back();free_ids.pop_back();nodes[id]=n;ages[id]=0;}
        else {if(nodes.size()>=1000000)throw std::runtime_error("arena node budget exhausted");id=static_cast<Id>(nodes.size());nodes.push_back(n);ages.push_back(0);}
        if(!count){atoms.emplace(s,id);atom_ids[s]=id;}
        return id;
    }
    Id make_hot(Sym s,const Id* args,size_t count){
        if(count<1||count>2)return make_known(s,args,count);
        size_t hash=(uint64_t(s)*0x9E3779B1u+uint64_t(args[0])*0x85EBCA77u+(count==2?uint64_t(args[1])*0xC2B2AE3Du:0))%hot_records.size();
        Id id=hot_records[hash];
        if(id!=NONE&&valid(id)){
            const auto& n=nodes[id];if(n.tag==s&&n.arity==count&&n.args[0]==args[0]&&(count==1||n.args[1]==args[1])){++record_hits;return id;}
        }
        id=make_known(s,args,count);hot_records[hash]=id;return id;
    }
    Id make(Sym s,const Id* args,size_t count) {
        if(count>4 || s>=labels.size()) throw std::runtime_error("invalid node");
        for(size_t i=0;i<count;++i)if(!valid(args[i]))throw std::runtime_error("invalid child");
        return make_known(s,args,count);
    }
    Id make(Sym s,const std::vector<Id>& args={}){return make(s,args.data(),args.size());}
    size_t live()const{return nodes.size()-free_ids.size();}
    // Explicit safe-point collection. All externally retained roots must be supplied.
    size_t collect(const std::vector<Id>& roots,bool minor=false){
        ++collections;if(minor)++minor_collections;
        hot_records.fill(NONE);
        gc_marked.assign(nodes.size(),0);gc_work.clear();auto& marked=gc_marked;auto& work=gc_work;
        auto mark=[&](Id id){if(!valid(id))throw std::runtime_error("invalid GC root");if(!marked[id]){marked[id]=1;if(!minor||ages[id]<2)work.push_back(id);}};
        for(auto r:roots)mark(r);
        for(auto& pair:atoms)mark(pair.second);
        if(minor)for(size_t i=0;i<nodes.size();++i)if(ages[i]>=2&&valid(static_cast<Id>(i)))mark(static_cast<Id>(i));
        while(!work.empty()){Id id=work.back();work.pop_back();if(minor&&ages[id]>=2)continue;const auto& n=nodes[id];for(size_t i=0;i<n.arity;++i)mark(n.args[i]);}
        size_t reclaimed=0;
        for(size_t i=0;i<nodes.size();++i)if(!marked[i]&&nodes[i].tag!=TAG_FREE){nodes[i].tag=TAG_FREE;ages[i]=0;free_ids.push_back(static_cast<Id>(i));++reclaimed;}else if(marked[i]&&ages[i]<2)++ages[i];
        return reclaimed;
    }
    Id atom(const std::string& s) {return make(symbol(s));}
    Id term(const std::string& s,std::initializer_list<Id> a) {return make(symbol(s),a);}
    std::string show(Id id,unsigned depth=0) const {
        if(depth>512)throw std::runtime_error("display depth budget exhausted");
        const Node& n=nodes.at(id); std::string out=labels.at(n.tag);
        if(n.arity) {out+='(';for(int i=0;i<n.arity;++i){if(i)out+=", ";out+=show(n.args[i],depth+1);}out+=')';}return out;
    }
    // Per-call exact DAG memo. Cached heights preserve the existing depth
    // limit even when a shared subtree is reached along a longer path.
    bool equal(Id x,Id y,unsigned depth=0) const {
        if(depth>512)throw std::runtime_error("equality depth budget exhausted");
        if(x==y)return true;
        const Node& a=nodes.at(x);const Node& b=nodes.at(y);
        if(a.tag!=b.tag||a.arity!=b.arity)return false;
        if(!a.arity)return true;
        if(a.args==b.args&&depth<512)return true;
        struct Entry {uint64_t stamp=0,key=0;unsigned height=0;};
        struct Memo {uint64_t stamp=0;std::array<Entry,1024> entries{};};
        static thread_local Memo memo;
        if(++memo.stamp==0){for(auto& entry:memo.entries)entry.stamp=0;++memo.stamp;}
        auto walk=[&](auto&& self,Id l,Id r,unsigned level,unsigned& height)->bool{
            if(level>512)throw std::runtime_error("equality depth budget exhausted");
            height=0;if(l==r)return true;
            const Node& left=nodes.at(l);const Node& right=nodes.at(r);
            if(left.tag!=right.tag||left.arity!=right.arity)return false;
            if(!left.arity)return true;
            uint64_t key=(uint64_t(l)<<32)|r;
            auto& entry=memo.entries[((uint64_t(l)*0x9e3779b1u)^(uint64_t(r)*0x85ebca77u))%memo.entries.size()];
            if(entry.stamp==memo.stamp&&entry.key==key&&level+entry.height<=512){height=entry.height;return true;}
            for(size_t i=0;i<left.arity;++i){unsigned h=0;if(!self(self,left.args[i],right.args[i],level+1,h))return false;height=std::max(height,h+1);}
            entry={memo.stamp,key,height};return true;
        };
        unsigned height=0;return walk(walk,x,y,depth,height);
    }
};
struct Expr { int var=-1; Sym tag=0; std::vector<Expr> args; };
Expr v(int x){if(x<0||x>=16)throw std::runtime_error("variable limit");return {x,0,{}};}
Expr p(Arena& a,const std::string& tag,std::initializer_list<Expr> children={}){if(children.size()>4)throw std::runtime_error("arity limit");return {-1,a.symbol(tag),children};}
struct Rule {Expr before,after;};
// Compiled rule IR: flat register-based matching and postorder construction.
// Register 0 holds the input. Every other read is dominated by a successful test
// or construction. No per-rule recursive expression traversal or binding reset.
constexpr size_t MAX_REGS=1024;
enum class MatchOp:uint8_t {Test,Equal};
struct MatchCode {MatchOp op; uint16_t src,other; Sym tag; uint8_t arity;};
struct BuildCode {Sym tag; uint16_t dest; uint8_t arity; std::array<uint16_t,4> args{};Id constant=NONE;};
struct CompiledRule {
    std::vector<MatchCode> tests;
    std::vector<BuildCode> builds;
    uint16_t result=0,next_reg=1;
    uint16_t alloc(size_t n=1){if(next_reg+n>MAX_REGS)throw std::runtime_error("compiled rule register budget exhausted");uint16_t r=next_reg;next_reg=static_cast<uint16_t>(next_reg+n);return r;}
    static CompiledRule compile(Arena& a,const Rule& rule){
        CompiledRule c;std::array<int,16> bindings;bindings.fill(-1);
        auto match=[&](auto&& self,const Expr& e,uint16_t src)->void{
            if(e.var>=0){int& b=bindings[e.var];if(b<0)b=src;else c.tests.push_back({MatchOp::Equal,src,static_cast<uint16_t>(b),0,0});return;}
            uint16_t base=c.alloc(e.args.size());
            c.tests.push_back({MatchOp::Test,src,base,e.tag,static_cast<uint8_t>(e.args.size())});
            for(size_t i=0;i<e.args.size();++i)self(self,e.args[i],static_cast<uint16_t>(base+i));
        };
        auto build=[&](auto&& self,const Expr& e)->uint16_t{
            if(e.var>=0)return static_cast<uint16_t>(bindings[e.var]);
            BuildCode b{e.tag,0,static_cast<uint8_t>(e.args.size()),{}};
            for(size_t i=0;i<e.args.size();++i)b.args[i]=self(self,e.args[i]);
            if(!b.arity)b.constant=a.make(b.tag);
            b.dest=c.alloc();c.builds.push_back(b);return b.dest;
        };
        match(match,rule.before,0);c.result=build(build,rule.after);return c;
    }
    bool match_from(const Arena& a,std::array<Id,MAX_REGS>& regs,size_t start)const{
        for(size_t i=start;i<tests.size();++i){const auto& t=tests[i];
            if(t.op==MatchOp::Equal){if(!a.equal(regs[t.src],regs[t.other]))return false;continue;}
            const Node& n=a.nodes[regs[t.src]];
            if(n.tag!=t.tag||n.arity!=t.arity)return false;
            for(size_t j=0;j<t.arity;++j)regs[t.other+j]=n.args[j];
        }return true;
    }
    void build_until(Arena& a,std::array<Id,MAX_REGS>& regs,size_t end)const{
        for(size_t i=0;i<end;++i){const auto& b=builds[i];
            if(b.constant!=NONE){regs[b.dest]=b.constant;continue;}
            std::array<Id,4> args;for(size_t j=0;j<b.arity;++j)args[j]=regs[b.args[j]];
            regs[b.dest]=a.make_known(b.tag,args.data(),b.arity);
        }
    }
    std::optional<Id> execute(Arena& a,Id root,std::array<Id,MAX_REGS>& regs)const{
        regs[0]=root;if(!match_from(a,regs,0))return {};
        build_until(a,regs,builds.size());return regs[result];
    }
    bool projectable(Sym tag,size_t arity)const{
        return !tests.empty()&&tests.front().op==MatchOp::Test&&tests.front().src==0&&
            !builds.empty()&&builds.back().dest==result&&builds.back().tag==tag&&builds.back().arity==arity&&arity>0;
    }
    bool project(Arena& a,const Node& root,std::array<Id,MAX_REGS>& regs,std::array<Id,4>& out)const{
        const auto& first=tests.front();
        for(size_t i=0;i<root.arity;++i)regs[first.other+i]=root.args[i];
        if(!match_from(a,regs,1))return false;
        build_until(a,regs,builds.size()-1);const auto& b=builds.back();
        for(size_t i=0;i<b.arity;++i)out[i]=regs[b.args[i]];
        return true;
    }

};
#include "native.hpp"
#include "trace.hpp"
#include "adaptive.hpp"
enum class Backend {Native,Compiled,Interpreted,Adaptive};
inline std::optional<Id> typed_intrinsic(Arena&,Id);
inline std::optional<bool> gate_truth(const Arena&,Id);
struct Engine {
    Arena& a; Backend backend;bool intrinsics=false,record_traces=false;
    std::unique_ptr<AdaptivePolicy> adaptive;
    AdaptivePolicy& policy(){if(!adaptive)adaptive=std::make_unique<AdaptivePolicy>();return *adaptive;}
    bool automatic()const{return backend==Backend::Adaptive;}
    struct HotRule {unsigned calls=0;std::unique_ptr<NativeProgram> program;};
    std::vector<HotRule> material_hot,project_hot;
    size_t native_count=0,native_bytes=0,native_calls=0,fused_steps=0,group_calls=0;
    struct HotGroup {uint32_t input=NONE,output=NONE;unsigned calls=0;std::unique_ptr<NativeProgram> program;};
    std::array<HotGroup,8> groups{};
    bool native_enabled=NativeProgram::supported();
    static constexpr unsigned HOT_THRESHOLD=64;
    static constexpr size_t MAX_NATIVE=64;
    struct AtomPlan {Id end;size_t steps;};
    std::unordered_map<Id,AtomPlan> atom_plans;
    struct TraceEntry{size_t visits=0;std::unique_ptr<TracePlan> plan;};
    std::unordered_map<uint32_t,TraceEntry> traces;
    std::unordered_map<std::string,TraceEntry> observed_traces;size_t observed_hits=0;
    size_t trace_compiled=0,trace_hits=0,trace_steps=0,trace_native_calls=0;
    std::vector<Rule> rules;
    std::vector<CompiledRule> code;
    std::unordered_map<uint64_t,std::vector<size_t>> index;
    // Dense hot-symbol index; bounded, with sparse fallback for large IDs.
    std::vector<const std::vector<size_t>*> fast_index;
    size_t direct_hits=0;
    std::vector<size_t> wildcards;
    std::array<Id,MAX_REGS> scratch{};
    NativeContext native_context{&a,nullptr,scratch.data(),{},{},{},{}};
    Id call_native(NativeProgram& fn){
        native_context.nodes=a.nodes.data();
        Id result=fn.call(&native_context);
        if(native_context.error){auto error=std::move(native_context.error);native_context.error=nullptr;std::rethrow_exception(error);}
        return result;
    }
    // Bounded shape cache: only skips rules whose immediate literal child
    // patterns cannot match. Deep tests and repeated variables still execute.
    struct CacheEntry {bool valid=false;std::array<uint32_t,5> shape{};std::vector<size_t> candidates;Id direct=NONE;};
    std::array<CacheEntry,64> cache{};
    struct DirectEntry{Id root=NONE,result=NONE;};
    std::array<DirectEntry,1024> direct_cache{};
    size_t direct_epoch=SIZE_MAX;
    void reset_direct(){for(auto& x:direct_cache)x.root=NONE;direct_epoch=a.collections;}
    DirectEntry& direct_slot(Id root){if(direct_epoch!=a.collections)reset_direct();return direct_cache[root%direct_cache.size()];}
    using Bindings=std::array<Id,16>;
    explicit Engine(Arena& arena,Backend b=Backend::Native):a(arena),backend(b){}
    Engine(const Engine&)=delete;Engine& operator=(const Engine&)=delete;
    static uint32_t key(Sym tag,size_t arity){return tag*5u+static_cast<uint32_t>(arity);}
    const std::vector<size_t>* lookup(Sym tag,size_t arity)const{
        auto k=key(tag,arity);if(k<fast_index.size())return fast_index[k];
        auto hit=index.find(k);return hit==index.end()?nullptr:&hit->second;
    }
    void add(Expr before,Expr after){
        unsigned bound=0; auto inspect=[&](auto&& self,const Expr& e,bool lhs,unsigned depth)->void {
            if(depth>64)throw std::runtime_error("rule depth budget exhausted");
            if(e.var>=0){if(e.var>=16||!e.args.empty())throw std::runtime_error("invalid variable");unsigned bit=1u<<e.var;if(lhs)bound|=bit;else if(!(bound&bit))throw std::runtime_error("unbound RHS variable");}
            else{if(e.tag>=a.labels.size()||e.args.size()>4||(a.scalar_bits.count(e.tag)&&!e.args.empty()))throw std::runtime_error("invalid expression");for(auto& c:e.args)self(self,c,lhs,depth+1);}
        };inspect(inspect,before,true,0);inspect(inspect,after,false,0);
        Rule rule{std::move(before),std::move(after)};
        auto compiled=CompiledRule::compile(a,rule);
        size_t id=rules.size();
        if(rule.before.var>=0)wildcards.push_back(id);
        else {
            auto k=key(rule.before.tag,rule.before.args.size());auto& bucket=index[k];bucket.push_back(id);
            if(k<20480){if(fast_index.size()<=k)fast_index.resize(k+1,nullptr);fast_index[k]=&bucket;}
        }
        rules.push_back(std::move(rule));code.push_back(std::move(compiled));material_hot.emplace_back();project_hot.emplace_back();atom_plans.clear();traces.clear();observed_traces.clear();
        for(auto& entry:cache)entry.valid=false;
        reset_direct();path_plans.clear();
        for(auto& group:groups)group=HotGroup{};
        if(adaptive)adaptive->invalidate();
    }
    bool match(const Expr& e,Id id,Bindings& b)const {
        if(e.var>=0){Id& slot=b[e.var];if(slot==NONE){slot=id;return true;}return a.equal(slot,id);}
        const Node& n=a.nodes.at(id);if(n.tag!=e.tag||n.arity!=e.args.size())return false;
        for(int i=0;i<n.arity;++i)if(!match(e.args[i],n.args[i],b))return false;
        return true;
    }
    Id build(const Expr& e,const Bindings& b){
        if(e.var>=0)return b[e.var];
        std::array<Id,4> children{};for(size_t i=0;i<e.args.size();++i)children[i]=build(e.args[i],b);return a.make(e.tag,children.data(),e.args.size());
    }
    std::optional<Id> rewrite_interpreted(Id root){
        if(!a.valid(root))throw std::runtime_error("invalid root");
        for(const Rule& rule:rules){Bindings b;b.fill(NONE);if(match(rule.before,root,b))return build(rule.after,b);}return {};
    }
    NativeProgram* hot_program(size_t rule,bool projected){
        if(!native_enabled)return nullptr;
        auto& hot=projected?project_hot[rule]:material_hot[rule];
        if(hot.program)return hot.program.get();
        unsigned threshold=automatic()?1:HOT_THRESHOLD;
        if(hot.calls<threshold&&++hot.calls==threshold&&native_count<MAX_NATIVE){
            hot.program=NativeProgram::compile(code[rule],projected);
            if(hot.program){++native_count;native_bytes+=hot.program->size;}else native_enabled=false;
        }
        return hot.program.get();
    }
    std::optional<Id> execute_rule(size_t i,Id root,bool native){
        if(native)if(auto fn=hot_program(i,false)){
            ++native_calls;scratch[0]=root;Id out=call_native(*fn);
            if(out==NONE)return {};
            return out;
        }
        return code[i].execute(a,root,scratch);
    }
    // A discriminating literal path narrows large ordered rule sets.
    // Rules with a variable/missing path stay in every relevant bucket.
    struct PathPlan {
        std::array<uint8_t,4> path{};size_t depth=0;
        std::unordered_map<uint32_t,std::vector<size_t>> buckets;
        std::vector<size_t> fallback;
    };
    std::unordered_map<uint32_t,PathPlan> path_plans;
    const std::vector<size_t>* path_candidates(const Node& root){
        auto source=lookup(root.tag,root.arity);
        if(!source||source->size()<16||source->size()>512||!wildcards.empty())return nullptr;
        uint32_t shape=key(root.tag,root.arity);
        auto [it,created]=path_plans.try_emplace(shape);
        auto& plan=it->second;
        if(created){
            struct Score{size_t coverage=0;std::set<uint32_t> keys;};
            std::map<unsigned,Score> scores;
            for(auto id:*source){
                if(std::any_of(code[id].tests.begin(),code[id].tests.end(),[](const MatchCode& t){return t.op==MatchOp::Equal;}))continue;
                auto visit=[&](auto&& self,const Expr& e,unsigned path,unsigned depth)->void{
                    if(e.var>=0)return;
                    if(depth){auto& score=scores[path];++score.coverage;score.keys.insert(key(e.tag,e.args.size()));}
                    if(depth<4)for(unsigned i=0;i<e.args.size();++i)self(self,e.args[i],path*4+i,depth+1);
                };
                visit(visit,rules[id].before,1,0);
            }
            size_t best=0;unsigned chosen=0;
            for(auto& [path,score]:scores){
                // Only useful paths constrain most rules and split into many keys.
                if(score.keys.size()<8||score.coverage*2<source->size())continue;
                size_t value=score.coverage*(score.keys.size()-1);
                if(value>best){best=value;chosen=path;}
            }
            if(chosen){
                std::array<uint8_t,4> reverse{};
                while(chosen>1){reverse[plan.depth++]=chosen%4;chosen/=4;}
                for(size_t i=0;i<plan.depth;++i)plan.path[i]=reverse[plan.depth-i-1];
                std::vector<std::pair<size_t,std::optional<uint32_t>>> literals;
                for(auto id:*source){
                    const Expr* expr=&rules[id].before;
                    for(size_t i=0;i<plan.depth&&expr;++i){
                        auto child=plan.path[i];expr=expr->var<0&&child<expr->args.size()?&expr->args[child]:nullptr;
                    }
                    std::optional<uint32_t> literal;
                    if(expr&&expr->var<0&&!std::any_of(code[id].tests.begin(),code[id].tests.end(),[](const MatchCode& t){return t.op==MatchOp::Equal;})){literal=key(expr->tag,expr->args.size());plan.buckets.try_emplace(*literal);}
                    else plan.fallback.push_back(id);
                    literals.emplace_back(id,literal);
                }
                for(auto& [literal,bucket]:plan.buckets)for(auto& [id,value]:literals)if(!value||*value==literal)bucket.push_back(id);
            }
        }
        if(!plan.depth)return nullptr;
        const Node* node=&root;
        for(size_t i=0;i<plan.depth;++i){auto child=plan.path[i];if(child>=node->arity)return &plan.fallback;node=&a.nodes[node->args[child]];}
        auto found=plan.buckets.find(key(node->tag,node->arity));
        return found==plan.buckets.end()?&plan.fallback:&found->second;
    }
    const std::vector<size_t>& candidates_for(const Node& n,Id* direct=nullptr){
        static const std::vector<size_t> empty;
        auto hit=lookup(n.tag,n.arity);
        if(!hit)return empty;
        const auto& candidates=*hit;
        if(candidates.size()>=16&&candidates.size()<=512)if(auto path=path_candidates(n))return *path;
        if(candidates.size()<3||candidates.size()>64)return candidates;
        std::array<uint32_t,5> shape{};shape[0]=key(n.tag,n.arity);
        uint64_t hash=shape[0]+1;
        for(size_t i=0;i<n.arity;++i){const auto& child=a.nodes[n.args[i]];shape[i+1]=key(child.tag,child.arity);hash=hash*31+shape[i+1];}
        auto& entry=cache[hash%cache.size()];
        if(!entry.valid||entry.shape!=shape){
            entry.valid=false;entry.shape=shape;entry.candidates.clear();entry.direct=NONE;
            for(auto id:candidates){
                const auto& args=rules[id].before.args;bool possible=true;
                for(size_t i=0;i<args.size();++i)if(args[i].var<0&&key(args[i].tag,args[i].args.size())!=shape[i+1]){possible=false;break;}
                if(possible)entry.candidates.push_back(id);
            }
            // Shape alone proves the first candidate if every non-root test
            // checks an immediate child and no equality checks are needed.
            if(!entry.candidates.empty()){
                const auto& c=code[entry.candidates.front()];bool complete=!c.tests.empty();
                if(complete){const auto& root=c.tests.front();
                    for(size_t i=1;i<c.tests.size();++i){const auto& t=c.tests[i];if(t.op!=MatchOp::Test||t.src<root.other||t.src>=root.other+root.arity){complete=false;break;}}
                }
                if(complete&&c.builds.size()==1&&c.builds[0].constant!=NONE&&c.result==c.builds[0].dest)entry.direct=c.builds[0].constant;
            }
            entry.valid=true;
        }
        if(direct)*direct=entry.direct;
        return entry.candidates;
    }
    std::optional<Id> rewrite_compiled(Id root,bool native=false,bool adaptive=false){
        if(!a.valid(root))throw std::runtime_error("invalid root");
        const Node& n=a.nodes[root];
        if(wildcards.empty()){
            if(adaptive&&rules.size()>=3){auto& slot=direct_slot(root);if(slot.root==root){++direct_hits;return slot.result;}}
            Id direct=NONE;const auto& candidates=candidates_for(n,adaptive?&direct:nullptr);
            if(direct!=NONE){direct_slot(root)={root,direct};++direct_hits;return direct;}
            for(auto i:candidates)if(auto r=execute_rule(i,root,native))return r;
            return {};
        }
        auto hit=lookup(n.tag,n.arity);const std::vector<size_t> empty;
        const auto& candidates=hit?*hit:empty;
        size_t i=0,j=0;
        while(i<candidates.size()||j<wildcards.size()){
            size_t id=(j==wildcards.size()||(i<candidates.size()&&candidates[i]<wildcards[j]))?candidates[i++]:wildcards[j++];
            if(auto r=execute_rule(id,root,native))return r;
        }return {};
    }
    std::optional<Id> rewrite_native(Id root){return rewrite_compiled(root,true);}
    // Conservative work estimate, cached per scalar/projection shape. An
    // equality test may traverse a large DAG, so weight it more heavily.
    size_t estimate(Sym tag,size_t arity)const{
        size_t cost=0;
        auto add=[&](size_t i){
            const auto& c=code[i];cost+=c.tests.size()+c.builds.size();
            for(auto& t:c.tests)if(t.op==MatchOp::Equal)cost+=64;
        };
        if(auto bucket=lookup(tag,arity))for(auto i:*bucket)add(i);
        for(auto i:wildcards)add(i);
        return std::min<size_t>(cost,1000000);
    }
    Strategy scalar_strategy(Sym tag,size_t arity,Family family){
        auto& p=policy().profile(family,key(tag,arity));
        if(!p.calls)p.work=estimate(tag,arity);
        if(p.calls<UINT32_MAX)++p.calls;
        Strategy mode=Strategy::Bytecode;
        if(family==Family::Scalar&&rules.size()<=2&&p.calls<=2&&p.work<=8)mode=Strategy::Interpret;
        else if(native_enabled&&p.work>3&&p.calls>=(p.work>=32?16u:64u))mode=Strategy::Native;
        policy().record(family,mode);return mode;
    }
    std::optional<Id> rewrite_adaptive(Id root){
        if(!a.valid(root))throw std::runtime_error("invalid root");
        const auto& n=a.nodes[root];
        if(wildcards.empty()){
            if(rules.size()>=3){auto& slot=direct_slot(root);if(slot.root==root){++direct_hits;policy().record(Family::Scalar,Strategy::Direct);return slot.result;}}
            Id direct=NONE;const auto& selected=candidates_for(n,&direct);
            if(direct!=NONE){direct_slot(root)={root,direct};++direct_hits;policy().record(Family::Scalar,Strategy::Direct);return direct;}
            // A single root test (with distinct variables) proves a capture
            // or constant result. Deep checks/repeated variables never skip.
            if(selected.size()==1){
                const auto& c=code[selected.front()];
                if(c.tests.size()==1){
                    const auto& t=c.tests.front();
                    if(c.builds.empty()){
                        if(c.result==0){policy().record(Family::Scalar,Strategy::Direct);return root;}
                        if(c.result>=t.other&&c.result<t.other+t.arity){policy().record(Family::Scalar,Strategy::Direct);return n.args[c.result-t.other];}
                    }
                    if(c.builds.size()==1&&c.builds.front().constant!=NONE){
                        policy().record(Family::Scalar,Strategy::Direct);return c.builds.front().constant;
                    }
                }
            }
            if(selected.empty()){policy().record(Family::Scalar,Strategy::Direct);return {};}
            auto mode=scalar_strategy(n.tag,n.arity,Family::Scalar);
            if(mode==Strategy::Interpret)return rewrite_interpreted(root);
            for(auto id:selected)if(auto r=execute_rule(id,root,mode==Strategy::Native))return r;
            return {};
        }
        auto mode=scalar_strategy(n.tag,n.arity,Family::Scalar);
        if(mode==Strategy::Interpret)return rewrite_interpreted(root);
        return rewrite_compiled(root,mode==Strategy::Native,false);
    }
    std::optional<Id> rewrite(Id root){
        std::optional<Id> out;
        if(backend==Backend::Interpreted)out=rewrite_interpreted(root);
        else if(automatic())out=rewrite_adaptive(root);
        else out=rewrite_compiled(root,backend==Backend::Native,backend==Backend::Native);
        if(!out&&intrinsics)return typed_intrinsic(a,root);
        return out;
    }
    NativeProgram* group_program(Sym tag,size_t count,Sym out_tag,size_t out_count){
        if(!native_enabled)return nullptr;
        uint32_t in=key(tag,count),out=key(out_tag,out_count);
        auto& group=groups[(uint64_t(in)*31+out)%groups.size()];
        if(group.input!=in||group.output!=out){group=HotGroup{};group.input=in;group.output=out;}
        if(group.program)return group.program.get();
        unsigned threshold=automatic()?1:HOT_THRESHOLD;
        if(group.calls<threshold&&++group.calls==threshold&&native_count<MAX_NATIVE){
            auto bucket=lookup(tag,count);if(!bucket||bucket->size()<2||bucket->size()>16)return nullptr;
            std::vector<const CompiledRule*> parts;
            for(auto i:*bucket){const auto& c=code[i];if(!c.projectable(out_tag,out_count))return nullptr;parts.push_back(&c);}
            group.program=NativeProgram::compile_many(parts,true,true);
            if(group.program){++native_count;native_bytes+=group.program->size;}else native_enabled=false;
        }
        return group.program.get();
    }
    // A consumer specifies the expected output record. If statically safe,
    // fuse the caller's input/output wrappers with the transformation.
    std::optional<std::array<Id,4>> project(Sym tag,const Id* args,size_t count,Sym out_tag,size_t out_count){
        if(!count||count>4||!out_count||out_count>4||tag>=a.labels.size()||out_tag>=a.labels.size())throw std::runtime_error("invalid projection shape");
        Node root{tag,static_cast<uint32_t>(count),{}};
        for(size_t i=0;i<count;++i){if(!a.valid(args[i]))throw std::runtime_error("invalid projection argument");root.args[i]=args[i];}
        auto fallback=[&]()->std::optional<std::array<Id,4>>{
            auto result=rewrite(a.make_known(tag,args,count));if(!result)return {};
            Node n=a.nodes[*result];if(n.tag!=out_tag||n.arity!=out_count)throw std::runtime_error("projection result shape mismatch");return n.args;
        };
        if(backend==Backend::Interpreted||!wildcards.empty())return fallback();
        bool use_native=backend==Backend::Native||(automatic()&&scalar_strategy(tag,count,Family::Projection)==Strategy::Native);
        if(use_native)if(auto fn=group_program(tag,count,out_tag,out_count)){
            for(size_t j=0;j<count;++j)native_context.input[j]=args[j];
            ++native_calls;++group_calls;Id status=call_native(*fn);if(status==NONE)return {};
            std::array<Id,4> out{};for(size_t j=0;j<out_count;++j)out[j]=native_context.output[j];return out;
        }
        for(auto i:candidates_for(root)){
            const auto& c=code[i];if(!c.projectable(out_tag,out_count))return fallback();
            std::array<Id,4> out{};
            if(use_native)if(auto fn=hot_program(i,true)){
                const auto& first=c.tests.front();for(size_t j=0;j<count;++j)scratch[first.other+j]=root.args[j];
                ++native_calls;Id status=call_native(*fn);
                if(status!=NONE){for(size_t j=0;j<out_count;++j)out[j]=native_context.output[j];return out;}continue;
            }
            if(c.project(a,root,scratch,out))return out;
        }
        return {};
    }
    // Guaranteed-terminating atom-to-atom chains may be fused in normalize,
    // never in step. A plan counts every original logical rewrite.
    std::optional<AtomPlan> atom_plan(Id root){
        if(!wildcards.empty()||a.nodes[root].arity!=0)return {};
        if(auto it=atom_plans.find(root);it!=atom_plans.end())return it->second;
        Id current=root;std::vector<Id> seen;
        for(size_t i=0;i<1000;++i){
            auto hit=lookup(a.nodes[current].tag,0);
            if(!hit||hit->empty()){
                AtomPlan plan{current,seen.size()};atom_plans.emplace(root,plan);return plan;
            }
            const auto& c=code[hit->front()];
            if(c.builds.size()!=1||c.builds[0].constant==NONE||c.result!=c.builds[0].dest)return {};
            if(std::find(seen.begin(),seen.end(),current)!=seen.end())return {};
            seen.push_back(current);current=c.builds[0].constant;
        }return {};
    }
    std::optional<Id> step(Id root,unsigned depth=0){
        if(depth>512)throw std::runtime_error("traversal depth budget exhausted");
        if(auto next=rewrite(root))return next;
        Node n=a.nodes.at(root);
        if(intrinsics&&n.arity==3&&a.labels[n.tag]=="Gate"){
            if(auto next=step(n.args[0],depth+1)){n.args[0]=*next;return a.make(n.tag,n.args.data(),3);}
            throw std::runtime_error("Gate condition did not resolve to a Boolean");
        }
        for(int i=0;i<n.arity;++i)if(auto next=step(n.args[i],depth+1)){
            n.args[i]=*next;return a.make(n.tag,n.args.data(),n.arity);
        }return {};
    }
    TracePlan* trace_plan(Id root,bool eager=false){
        if(intrinsics||!wildcards.empty()||a.nodes[root].arity==0)return nullptr;
        auto key_id=key(a.nodes[root].tag,a.nodes[root].arity);
        if(traces.size()>=128&&!traces.count(key_id))return nullptr;
        auto& entry=traces[key_id];if(entry.plan)return entry.plan.get();
        if(entry.visits>=4)return nullptr;
        if(!eager&&++entry.visits<4)return nullptr;
        entry.visits=4;
        auto bucket=lookup(a.nodes[root].tag,a.nodes[root].arity);
        if(!bucket)return nullptr;
        size_t first=SIZE_MAX;
        for(auto idx:*bucket){Bindings b;b.fill(NONE);if(match(rules[idx].before,root,b)){first=idx;break;}}
        if(first==SIZE_MAX)return nullptr;
        Expr current=rules[first].after;size_t steps=1;
        // 0: no possible rewrite; 1: proven next rewrite; -1: ambiguous.
        auto advance=[&](auto&& self,Expr& value)->int{
            if(value.var>=0)return -1;
            if(auto next=lookup(value.tag,value.args.size()))for(auto id:*next){
                if(trace_disjoint(rules[id].before,value))continue;
                std::array<const Expr*,16> bindings{};
                if(!substitute_trace(rules[id].before,value,bindings))return -1;
                try{size_t budget=512;value=trace_replace(rules[id].after,bindings,budget);return 1;}
                catch(const std::exception&){return -1;}
            }
            for(auto& child:value.args){int status=self(self,child);if(status)return status;}
            return 0;
        };
        while(steps<16){
            Expr next=current;
            if(advance(advance,next)!=1||expr_size(next)>512)break;
            current=std::move(next);++steps;
        }
        if(steps<2)return nullptr;
        try{
            auto out=std::make_unique<TracePlan>();
            out->code=CompiledRule::compile(a,{rules[first].before,current});out->steps=steps;out->first_rule=first;
            if(native_enabled&&(automatic()||backend==Backend::Native)&&native_count<MAX_NATIVE){
                out->native=NativeProgram::compile(out->code,false);
                if(out->native){++native_count;native_bytes+=out->native->size;}
            }
            entry.plan=std::move(out);++trace_compiled;return entry.plan.get();
        }catch(const std::exception&){return nullptr;}
    }
    std::optional<Id> execute_trace(TracePlan& plan,Id root){
        const auto& n=a.nodes[root];
        if(auto candidates=lookup(n.tag,n.arity))for(auto i:*candidates){
            if(i>=plan.first_rule)break;
            Bindings b;b.fill(NONE);if(match(rules[i].before,root,b))return {};
        }
        if(plan.native){scratch[0]=root;++trace_native_calls;Id out=call_native(*plan.native);if(out==NONE)return {};return out;}
        return plan.code.execute(a,root,scratch);
    }
    std::optional<Expr> exact_expr(Id id,size_t& budget,size_t depth=0){
        if(!budget||depth>50)return {};
        --budget;Node n=a.nodes[id];Expr out{-1,n.tag,{}};
        for(size_t j=0;j<n.arity;++j){auto child=exact_expr(n.args[j],budget,depth+1);if(!child)return {};out.args.push_back(std::move(*child));}
        return out;
    }
    std::string exact_key(const Expr& expr){
        std::string result;
        auto append=[&](auto&& self,const Expr& x)->void{uint32_t k=key(x.tag,x.args.size());for(unsigned i=0;i<4;++i)result+=char(k>>(i*8));for(auto& c:x.args)self(self,c);};
        append(append,expr);return result;
    }
    std::optional<std::pair<Id,size_t>> observed(Id root,size_t budget){
        if(!record_traces||intrinsics||backend==Backend::Interpreted||budget<2)return {};
        size_t cap=128;auto input=exact_expr(root,cap);if(!input)return {};
        auto signature=exact_key(*input);
        if(observed_traces.size()>=128&&!observed_traces.count(signature))return {};
        auto& cached=observed_traces[signature];
        if(cached.plan&&cached.plan->steps<budget){
            auto& plan=*cached.plan;std::optional<Id> result;
            if(plan.native){scratch[0]=root;Id out=call_native(*plan.native);if(out!=NONE)result=out;}
            else result=plan.code.execute(a,root,scratch);
            if(result){++observed_hits;return std::make_pair(*result,plan.steps);}
        }
        if(cached.plan||++cached.visits<2)return {};
        Id current=root;size_t steps=0;
        for(;steps<std::min<size_t>(16,budget-1);++steps){auto next=step(current);if(!next)break;current=*next;}
        if(steps>=2){
            cap=128;if(auto output=exact_expr(current,cap)){
                try{
                    auto plan=std::make_unique<TracePlan>();plan->code=CompiledRule::compile(a,{*input,*output});plan->steps=steps;
                    if(native_enabled&&native_count<MAX_NATIVE&&(automatic()||backend==Backend::Native)){plan->native=NativeProgram::compile(plan->code,false);if(plan->native)++native_count;}
                    cached.plan=std::move(plan);
                }catch(const std::exception&){/* retain reference result */}
            }
        }
        if(steps)return std::make_pair(current,steps);
        return {};
    }
    Id normalize(Id root,size_t limit=1000){
        if(!a.valid(root))throw std::runtime_error("invalid root");
        for(size_t i=0;i<=limit;++i){
            if(auto trace=observed(root,limit-i)){root=trace->first;i+=trace->second-1;continue;}
            if(backend==Backend::Native||automatic())if(auto plan=atom_plan(root)){
                if(plan->steps>limit-i)throw std::runtime_error("rewrite budget exhausted");
                fused_steps+=plan->steps;if(automatic()&&plan->steps)policy().record(Family::Normalize,Strategy::Fusion);return plan->end;
            }
            if(backend!=Backend::Interpreted)if(auto plan=trace_plan(root)){
                if(plan->steps<=limit-i)if(auto next=execute_trace(*plan,root)){
                    root=*next;i+=plan->steps-1;++trace_hits;trace_steps+=plan->steps;continue;
                }
            }
            auto next=step(root);if(!next)return root;if(i==limit)break;root=*next;
        }throw std::runtime_error("rewrite budget exhausted");
    }
};
// Stable named slots expose focused operations without scanning other systems.
struct Slots {
    Engine& e;std::unordered_map<std::string,Id> values;
    std::unordered_map<std::string,uint64_t> versions{};
    uint64_t version(const std::string& name)const{auto it=versions.find(name);return it==versions.end()?0:it->second;}
    std::function<void(const std::vector<std::string>&)> on_change{},audit{};
    // Structural equality (not allocation identity) defines a publication.
    void set(const std::string& name,Id id){
        if(!e.a.valid(id))throw std::runtime_error("invalid slot value");
        auto i=values.find(name);if(i!=values.end()&&e.a.equal(i->second,id))return;
        auto& rev=versions[name];if(rev==UINT64_MAX)throw std::runtime_error("slot version exhausted");
        values[name]=id;++rev;if(audit)audit({name});if(on_change)on_change({name});
    }
    Id get(const std::string& name)const{auto i=values.find(name);if(i==values.end())throw std::runtime_error("unknown slot "+name);return i->second;}
    void commit(const std::vector<std::string>& names,const Id* ids){
        std::vector<std::string> changed;std::vector<bool> replace(names.size());
        if(names.size()>1024)throw std::runtime_error("too many committed slots");
        // Check every name/value/equality before publishing any replacement.
        for(size_t i=0;i<names.size();++i){
            if(!e.a.valid(ids[i]))throw std::runtime_error("invalid slot value");
            for(size_t j=0;j<i;++j)if(names[j]==names[i])throw std::runtime_error("duplicate slot");
            replace[i]=!e.a.equal(get(names[i]),ids[i]);if(replace[i]){if(version(names[i])==UINT64_MAX)throw std::runtime_error("slot version exhausted");changed.push_back(names[i]);}
        }
        for(auto& name:changed)versions.try_emplace(name,0);
        for(size_t i=0;i<names.size();++i)if(replace[i]){values.at(names[i])=ids[i];++versions.at(names[i]);}
        if(audit&&!changed.empty())audit(changed);
        if(on_change&&!changed.empty())on_change(changed);
    }
    // Variant for host event publication: permit new slots, but reserve all
    // container storage before installing any value.
    void commit_creating(const std::vector<std::string>& names,const Id* ids){
        std::vector<std::string> changed,created;
        if(names.size()>1024)throw std::runtime_error("too many committed slots");
        std::set<std::string> unique;
        for(size_t i=0;i<names.size();++i){
            if(!unique.insert(names[i]).second||!e.a.valid(ids[i]))throw std::runtime_error("invalid atomic publication");
            auto it=values.find(names[i]);if(it==values.end()||!e.a.equal(it->second,ids[i])){
                if(version(names[i])==UINT64_MAX)throw std::runtime_error("slot version exhausted");
                changed.push_back(names[i]);if(it==values.end())created.push_back(names[i]);
            }
        }
        size_t inserted=0;
        try{
            for(auto& n:changed)versions.try_emplace(n,0);
            for(auto& n:created){values.emplace(n,NONE);++inserted;}
        }catch(...){for(size_t i=0;i<inserted;++i)values.erase(created[i]);throw;}
        for(size_t i=0;i<names.size();++i)if(values.at(names[i])==NONE||std::find(changed.begin(),changed.end(),names[i])!=changed.end()){
            values.at(names[i])=ids[i];++versions.at(names[i]);
        }
        if(audit&&!changed.empty())audit(changed);
        if(on_change&&!changed.empty())on_change(changed);
    }
    bool apply(const std::string& name){Id old=get(name);auto next=e.rewrite(old);if(!next)return false;set(name,*next);return true;}
    void reduce(const std::string& name){Id next=e.normalize(get(name));set(name,next);}
    bool exchange(const std::string& first,const std::string& second){
        if(first==second)throw std::runtime_error("exchange requires distinct slots");
        Id x=get(first),y=get(second);
        Sym world=e.a.symbol("World");Id args[]={x,y};
        auto next=e.project(world,args,2,world,2);if(!next)return false;
        commit({first,second},next->data());return true;
    }
    size_t collect(std::vector<Id> roots={},bool minor=false){for(const auto& entry:values)roots.push_back(entry.second);return e.a.collect(roots,minor);}
};
#include "lanes.hpp"
#include "strand.hpp"
#include "scheduler.hpp"
#include "depth.hpp"
#include "batch.hpp"
#include "fused_batch.hpp"
#include "state.hpp"
#include "flow.hpp"
#include "search.hpp"
#include "data.hpp"
#include "typed.hpp"
#include "devices.hpp"
#include "systems.hpp"
#include "host_async.hpp"
#include "tape.hpp"
#include "image.hpp"
#include "targets.hpp"
#include "gpu_rules.hpp"
#include "inspect.hpp"
#include "modifiers.hpp"
void check(bool ok,const char* name){if(!ok)throw std::runtime_error(std::string("FAIL: ")+name);std::cout<<"PASS: "<<name<<'\n';}
// Compile a Turing transition. The two lists store nearest cells first.
void transition(Engine& e,const std::string& q,const std::string& read,const std::string& next,const std::string& write,char direction){
    auto& a=e.a;auto Q=p(a,q),R=p(a,read),N=p(a,next),W=p(a,write),E=p(a,"Nil"),B=p(a,"Blank");
    auto machine=[&](Expr state,Expr l,Expr c,Expr r){return p(a,"Machine",{state,l,c,r});};
    auto cons=[&](Expr x,Expr rest){return p(a,"Cons",{x,rest});};
    if(direction=='L'){
        e.add(machine(Q,cons(v(0),v(1)),R,v(2)),machine(N,v(1),v(0),cons(W,v(2))));
        e.add(machine(Q,E,R,v(2)),machine(N,E,B,cons(W,v(2))));
    }else if(direction=='R'){
        e.add(machine(Q,v(0),R,cons(v(1),v(2))),machine(N,cons(W,v(0)),v(1),v(2)));
        e.add(machine(Q,v(0),R,E),machine(N,cons(W,v(0)),B,E));
    }else if(direction=='S')e.add(machine(Q,v(0),R,v(1)),machine(N,v(0),W,v(1)));
    else throw std::runtime_error("invalid direction");
}
void demos(){
    Arena a;Engine e(a);
    auto z=a.atom("Zero"),s1=a.term("S",{z}),s2=a.term("S",{s1});
    e.add(p(a,"Add",{p(a,"Zero"),v(0)}),v(0));
    e.add(p(a,"Add",{p(a,"S",{v(0)}),v(1)}),p(a,"S",{p(a,"Add",{v(0),v(1)})}));
    Id sum=e.normalize(a.term("Add",{s2,s1}));check(a.show(sum)=="S(S(S(Zero)))","structural addition (2 + 1 = 3)");
    e.add(p(a,"Pair",{v(0),v(0)}),p(a,"Equal"));
    check(e.rewrite(a.term("Pair",{s1,s1})).has_value()&&!e.rewrite(a.term("Pair",{s1,s2})).has_value(),"repeated variables enforce equality");
    bool rejected=false;try{e.add(p(a,"Bad"),v(4));}catch(const std::runtime_error&){rejected=true;}check(rejected,"reject unbound replacement variable");
    // A single root replacement represents an atomic cross-system commit.
    e.add(p(a,"World",{p(a,"Packet",{v(0)}),v(1)}),p(a,"World",{p(a,"Empty"),p(a,"Cons",{v(0),v(1)})}));
    Id nil=a.atom("Nil"),msg=a.atom("Hello"),packet=a.term("Packet",{msg}),world=a.term("World",{packet,nil});
    auto result=e.rewrite(world);check(result&&a.show(*result)=="World(Empty, Cons(Hello, Nil))"&&a.show(world)=="World(Packet(Hello), Nil)"&&!e.rewrite(*result),"atomic network-to-storage exchange and failed-match no-op");
    Engine tm(a);transition(tm,"Carry","1","Carry","0",'L');transition(tm,"Carry","0","Halt","1",'S');transition(tm,"Carry","Blank","Halt","1",'S');
    auto zero=a.atom("0"),one=a.atom("1"),blank=a.atom("Blank"),carry=a.atom("Carry"),halt=a.atom("Halt");
    auto cons=[&](Id x,Id rest){return a.term("Cons",{x,rest});};
    Id tape=a.term("Machine",{carry,cons(one,cons(zero,cons(one,nil))),one,nil});
    std::cout<<"Turing machine: binary increment of 1011\n  "<<a.show(tape)<<'\n';
    for(int i=0;i<20&&a.nodes[tape].args[0]!=halt;++i){auto next=tm.rewrite(tape);if(!next)throw std::runtime_error("stuck");tape=*next;std::cout<<"  "<<a.show(tape)<<'\n';}
    check(a.equal(tape,a.term("Machine",{halt,cons(one,nil),one,cons(zero,cons(zero,nil))})),"Turing tape 1011 -> 1100");
    Id overflow=tm.normalize(a.term("Machine",{carry,nil,one,nil}));check(a.equal(overflow,a.term("Machine",{halt,nil,one,cons(zero,nil)})),"Turing tape extends left (1 -> 10)");
    transition(tm,"Move","1","Halt","0",'R');
    check(a.equal(tm.normalize(a.term("Machine",{a.atom("Move"),nil,one,nil})),a.term("Machine",{halt,cons(zero,nil),blank,nil})),"Turing tape extends right");
    check(a.equal(tm.normalize(a.term("Machine",{a.atom("Move"),nil,one,cons(one,nil)})),a.term("Machine",{halt,cons(zero,nil),one,nil})),"Turing move right onto existing cell");
    Engine loop(a);loop.add(p(a,"Again"),p(a,"Again"));bool budget=false;try{loop.normalize(a.atom("Again"),4);}catch(const std::runtime_error&){budget=true;}check(budget,"nonterminating rule stopped by budget");
}
// Finite-domain specialization: pre-evaluate all binary input combinations
// using the source rules. The result is a packed machine-executable truth table.
// This is a specialization, not a general native-code compiler.
struct BinaryKernel {
    uint8_t truth=0;
    uint8_t eval(uint8_t key)const{return (truth>>key)&1u;}
    static BinaryKernel compile(Engine& e,const std::array<Id,8>& inputs,Id zero,Id one){
        BinaryKernel k;
        for(unsigned i=0;i<8;++i){auto r=e.rewrite(inputs[i]);if(!r||(*r!=zero&&*r!=one))throw std::runtime_error("not a total binary kernel");if(*r==one)k.truth|=uint8_t(1u<<i);}
        return k;
    }
};
volatile uint64_t benchmark_sink=0;
template<class F> double time_ms(F&& f,uint64_t expected){auto t=std::chrono::steady_clock::now();uint64_t out=f();auto end=std::chrono::steady_clock::now();if(out!=expected)throw std::runtime_error("benchmark checksum mismatch");benchmark_sink=out;return std::chrono::duration<double,std::milli>(end-t).count();}
uint32_t random_step(uint32_t& rng){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
void differential_tests(){
    Arena a;Engine e(a);
    e.add(p(a,"Pair",{p(a,"Box",{v(0)}),p(a,"Box",{v(0)})}),p(a,"Same",{v(0)}));
    e.add(p(a,"Pair",{v(0),v(1)}),p(a,"PairResult",{v(1),v(0)}));
    e.add(p(a,"Pair",{v(0)}),v(0));
    e.add(p(a,"Wrap",{v(0)}),p(a,"Nested",{p(a,"Box",{v(0)}),v(0)}));
    Engine adaptive_engine(a,Backend::Adaptive);for(const auto& rule:e.rules)adaptive_engine.add(rule.before,rule.after);
    Id zero=a.atom("0"),one=a.atom("1"),nil=a.atom("Nil");
    std::vector<Id> pool{zero,one,nil};uint32_t rng=12345;
    for(int i=0;i<300;++i){Id child=pool[random_step(rng)%pool.size()];pool.push_back(a.term("Box",{child}));}
    for(int i=0;i<2000;++i){
        Id l=pool[random_step(rng)%pool.size()],r=pool[random_step(rng)%pool.size()];Id root;
        switch(i%5){
        case 0:root=a.term("Pair",{a.term("Box",{l}),a.term("Box",{l})});break;
        case 1:root=a.term("Pair",{l,r});break;
        case 2:root=a.term("Pair",{l});break;
        case 3:root=a.term("Wrap",{l});break;
        default:root=a.term("Unmatched",{l,r});break;
        }
        auto x=e.rewrite_interpreted(root),y=e.rewrite_compiled(root),z=e.rewrite_native(root),w=adaptive_engine.rewrite(root);
        if(x.has_value()!=y.has_value()||x.has_value()!=z.has_value()||x.has_value()!=w.has_value()||
           (x&&(!a.equal(*x,*y)||!a.equal(*x,*z)||!a.equal(*x,*w))))throw std::runtime_error("differential mismatch");
    }
    check(true,"2,000 adaptive/native/bytecode/interpreted differential cases");
    if(e.native_enabled)check(e.native_count>0&&e.native_calls>0,"hot rules executed generated x64 machine code");
    else std::cout<<"SKIP: native x64 unavailable; bytecode fallback tested\n";
    // Distinct allocations that have the same structure must still compare equal.
    auto left=a.term("Box",{zero}),right=a.term("Box",{zero});
    auto same=e.rewrite_compiled(a.term("Pair",{left,right}));
    check(left!=right&&same&&a.show(*same)=="Same(0)","compiled repeated variable compares structural equality");
    Engine priority(a);priority.add(p(a,"Only",{p(a,"0")}),p(a,"First"));priority.add(v(0),p(a,"Default"));priority.add(p(a,"Only",{v(0)}),p(a,"Last"));
    check(a.show(*priority.rewrite_compiled(a.term("Only",{zero})))=="First"&&a.show(*priority.rewrite_compiled(a.term("Only",{one})))=="Default"&&a.show(*priority.rewrite_compiled(nil))=="Default","indexed dispatch preserves wildcard priority");
    Engine cached(a);
    cached.add(p(a,"Pick",{p(a,"Box",{p(a,"0")})}),p(a,"IsZero"));
    cached.add(p(a,"Pick",{p(a,"Box",{p(a,"1")})}),p(a,"IsOne"));
    cached.add(p(a,"Pick",{p(a,"Other")}),p(a,"IsOther"));
    auto pick0=a.term("Pick",{a.term("Box",{zero})}),pick1=a.term("Pick",{a.term("Box",{one})}),picknil=a.term("Pick",{a.term("Box",{nil})});
    check(a.show(*cached.rewrite_compiled(pick0))=="IsZero"&&a.show(*cached.rewrite_compiled(pick1))=="IsOne"&&!cached.rewrite_compiled(picknil),"shape cache retains deep pattern checks");
    cached.add(p(a,"Pick",{p(a,"Box",{v(0)})}),v(0));
    check(cached.rewrite_compiled(picknil)==nil,"shape cache invalidated when rules are added");
    Engine direct(a);direct.add(p(a,"Shape",{p(a,"0")}),p(a,"A"));direct.add(p(a,"Shape",{p(a,"1")}),p(a,"B"));direct.add(p(a,"Shape",{v(0)}),p(a,"C"));
    Id shaped=a.term("Shape",{one});
    check(direct.rewrite(shaped)==a.atom("B")&&direct.direct_hits==1,"adaptive shape dispatch proves constant result without running rule");
    direct.add(v(0),p(a,"Fallback"));
    check(direct.rewrite(shaped)==a.atom("B"),"adaptive dispatch preserves priority after wildcard registration");
    // Verify recursive normalization and rule mutation after execution.
    Engine nested(a);nested.add(p(a,"Go"),p(a,"Done"));
    Id wrapped=a.term("Outer",{a.atom("Go")});Id compiled=nested.normalize(wrapped);
    nested.backend=Backend::Interpreted;Id interpreted=nested.normalize(wrapped);nested.backend=Backend::Compiled;
    check(a.equal(compiled,interpreted)&&a.show(compiled)=="Outer(Done)","nested reduction backend equivalence");
    nested.add(p(a,"Done"),p(a,"Finished"));check(a.show(nested.normalize(wrapped))=="Outer(Finished)","new rules indexed after execution");
    Arena s;Engine controller(s);Slots slots{controller,{}};
    controller.add(p(s,"World",{p(s,"Packet",{v(0)}),v(1)}),p(s,"World",{p(s,"Empty"),p(s,"Cons",{v(0),v(1)})}));
    slots.set("net",s.term("Packet",{s.atom("Hello")}));slots.set("storage",s.atom("Nil"));slots.set("other",s.term("Packet",{s.atom("Keep")}));
    check(slots.exchange("net","storage")&&s.show(slots.get("storage"))=="Cons(Hello, Nil)"&&s.show(slots.get("net"))=="Empty"&&s.show(slots.get("other"))=="Packet(Keep)"&&!slots.exchange("net","storage"),"focused two-slot commit, isolation and no-match");
    Engine bad(s);Slots badslots{bad,{}};bad.add(p(s,"World",{v(0),v(1)}),p(s,"Invalid"));
    badslots.set("a",s.atom("A"));badslots.set("b",s.atom("B"));bool rejected=false;try{badslots.exchange("a","b");}catch(const std::runtime_error&){rejected=true;}
    check(rejected&&s.show(badslots.get("a"))=="A"&&s.show(badslots.get("b"))=="B","invalid two-slot replacement leaves both unchanged");
    size_t before=s.nodes.size();for(int i=0;i<100;++i)s.term("Unused",{s.atom("Data")});
    size_t allocated=s.nodes.size();size_t freed=slots.collect();
    check(freed>=100&&s.show(slots.get("storage"))=="Cons(Hello, Nil)"&&s.show(slots.get("other"))=="Packet(Keep)","collector preserves reachable shared state");
    for(int i=0;i<50;++i)s.term("Unused",{s.atom("Data")});
    check(s.nodes.size()==allocated&&allocated>before,"arena reuses reclaimed node slots");
    // Explicitly retained root keeps its shared descendants alive even if parent IDs
    // are lower than newer child IDs after free-list reuse.
    Arena gc;auto atom=gc.atom("A"),child=gc.term("Child",{atom}),parent=gc.term("Parent",{child,child});gc.collect({parent});
    check(gc.show(parent)=="Parent(Child(A), Child(A))"&&gc.live()==3,"collector marks shared descendants once");
}
void performance_tests(){
    Arena a;Engine e(a);
    e.add(p(a,"Send",{p(a,"Packet",{v(0)}),v(1)}),p(a,"Result",{p(a,"Empty"),p(a,"Cons",{v(0),v(1)})}));
    e.add(p(a,"Send",{v(0),v(1)}),p(a,"Result",{v(0),v(1)}));
    Id msg=a.atom("Hello"),packet=a.term("Packet",{msg}),nil=a.atom("Nil"),empty=a.atom("Empty");
    Sym send=a.symbol("Send"),out=a.symbol("Result");
    Id args[]={packet,nil};
    // Compare projected results to materialized semantics; native functions
    // must continue to work after arena reallocation and collection.
    for(int i=0;i<200;++i){
        auto expected=e.rewrite_interpreted(a.make(send,args,2));auto projected=e.project(send,args,2,out,2);
        if(!expected||!projected||!a.equal(a.nodes[*expected].args[0],(*projected)[0])||!a.equal(a.nodes[*expected].args[1],(*projected)[1]))throw std::runtime_error("project differential mismatch");
        if(i%16==0)a.collect({packet,nil});
    }
    if(e.native_enabled)check(e.group_calls>0&&e.native_calls>0,"native projected rewrite survives GC and arena changes");
    else check(true,"projected bytecode fallback survives GC");
    Id wrong[]={empty,nil};auto unchanged=e.project(send,wrong,2,out,2);
    check(unchanged&&(*unchanged)[0]==empty&&(*unchanged)[1]==nil,"projected no-match preserves rule order");
    size_t before=a.nodes.size();for(int i=0;i<50;++i){auto r=e.project(send,wrong,2,out,2);if(!r)throw std::runtime_error("projection missing");}
    check(a.nodes.size()==before,"projection avoids input and output wrapper allocation");
    if(e.native_enabled)check(e.group_calls>0,"native rule-group dispatch preserves source ordering");
    Engine added(a);added.add(p(a,"P",{p(a,"0")}),p(a,"R",{p(a,"0")}));added.add(p(a,"P",{p(a,"1")}),p(a,"R",{p(a,"1")}));
    Id x=a.atom("X");Id xx[]={x};Sym pp=a.symbol("P"),rrr=a.symbol("R");
    for(int i=0;i<100;++i)if(added.project(pp,xx,1,rrr,1))throw std::runtime_error("unexpected match");
    added.add(p(a,"P",{v(0)}),p(a,"R",{v(0)}));
    auto new_match=added.project(pp,xx,1,rrr,1);
    check(new_match&&(*new_match)[0]==x,"native group invalidates when rules are added");
    Engine fallback(a);fallback.add(v(0),v(0));auto result=fallback.project(send,args,2,send,2);
    check(result&&(*result)[0]==packet&&(*result)[1]==nil,"projection materializes root for wildcard fallback");
    Engine invalid(a);invalid.add(p(a,"Send",{v(0),v(1)}),p(a,"Invalid"));bool rejected=false;
    try{invalid.project(send,args,2,out,2);}catch(const std::runtime_error&){rejected=true;}check(rejected,"projection rejects incompatible result shape");
    // Wildcard native lowering, including no Test op and a captured root.
    Engine wild(a);wild.add(v(0),v(0));for(int i=0;i<200;++i)if(wild.rewrite_native(packet)!=packet)throw std::runtime_error("wildcard JIT mismatch");
    check(!wild.native_enabled||wild.native_count==1,"native wildcard rule preserves root capture");
    Arena records;Id token=records.atom("Token");Sym cell=records.symbol("Cell");
    Id rr[]={token};Id cell1=records.make_hot(cell,rr,1),cell2=records.make_hot(cell,rr,1);
    check(cell1==cell2&&records.record_hits==1,"hot immutable records reuse identical allocations");
    records.collect({});Id other=records.term("Other",{token});Id cell3=records.make_hot(cell,rr,1);
    check(other!=cell3&&records.show(cell3)=="Cell(Token)","hot record cache invalidates on reclamation");
    Engine chain(a);chain.add(p(a,"A"),p(a,"B"));chain.add(p(a,"B"),p(a,"C"));Id start=a.atom("A"),end=a.atom("C");
    check(chain.normalize(start)==end&&chain.fused_steps==2&&chain.step(start)==a.atom("B"),"fusion preserves observable single-step transitions");
    bool budget=false;try{chain.normalize(start,1);}catch(const std::runtime_error&){budget=true;}
    check(budget,"fused chain retains logical step budget");
    chain.add(p(a,"C"),p(a,"D"));check(chain.normalize(start)==a.atom("D"),"fused plans invalidated by new rules");
    // A nonterminating atom cycle must not be treated as a terminal result.
    chain.add(p(a,"D"),p(a,"A"));budget=false;try{chain.normalize(start,10);}catch(const std::runtime_error&){budget=true;}
    check(budget,"fusion rejects cyclic chains");
}
void report_samples(const char* label,std::vector<double> values){
    std::sort(values.begin(),values.end());std::cout<<std::setw(23)<<label<<" median="<<values[values.size()/2]<<" min="<<values.front()<<" max="<<values.back()<<'\n';
}
void benchmark(size_t count){
    Arena a;Engine e(a);Id zero=a.atom("0"),one=a.atom("1");std::array<Id,8> roots{};
    const auto reference=[](unsigned key)->uint8_t{return (key&3u)!=0&&key!=7;};
    auto t0=std::chrono::steady_clock::now();
    for(unsigned i=0;i<8;++i){auto bit=[&](unsigned shift){return ((i>>shift)&1)?one:zero;};auto pat=[&](unsigned shift){return p(a,((i>>shift)&1)?"1":"0");};roots[i]=a.term("Rule110",{bit(2),bit(1),bit(0)});e.add(p(a,"Rule110",{pat(2),pat(1),pat(0)}),p(a,reference(i)?"1":"0"));}
    auto load_us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-t0).count();
    auto t=std::chrono::steady_clock::now();auto kernel=BinaryKernel::compile(e,roots,zero,one);auto compile_us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-t).count();
    bool valid=true;for(unsigned i=0;i<8;++i)valid&=kernel.eval(i)==reference(i);check(valid&&kernel.truth==110,"compiled kernel agrees for all 8 inputs");
    std::vector<uint8_t> data(count);uint32_t rng=0x9e3779b9u;uint64_t expected=0;
    for(auto& key:data){key=random_step(rng)&7;expected+=reference(key);}
    auto generic=[&](){uint64_t s=0;for(auto key:data){auto r=e.rewrite_interpreted(roots[key]);if(!r)throw std::runtime_error("no rule");s+=(*r==one);}return s;};
    auto bytecode=[&](){uint64_t s=0;for(auto key:data){auto r=e.rewrite_compiled(roots[key]);if(!r)throw std::runtime_error("no rule");s+=(*r==one);}return s;};
    auto jit=[&](){uint64_t s=0;for(auto key:data){auto r=e.rewrite_native(roots[key]);if(!r)throw std::runtime_error("no native rule");s+=(*r==one);}return s;};
    auto adaptive=[&](){uint64_t s=0;for(auto key:data){auto r=e.rewrite(roots[key]);if(!r)throw std::runtime_error("no adaptive rule");s+=(*r==one);}return s;};
    auto compiled=[&](){uint64_t s=0;for(auto key:data)s+=kernel.eval(key);return s;};
    auto native=[&](){uint64_t s=0;for(auto key:data)s+=reference(key);return s;};
    auto native_lut=[&](){uint64_t s=0;for(auto key:data)s+=(110u>>key)&1u;return s;};
    auto run=[&](int n){switch(n){case 0:return time_ms(generic,expected);case 1:return time_ms(bytecode,expected);case 2:return time_ms(jit,expected);case 3:return time_ms(adaptive,expected);case 4:return time_ms(compiled,expected);case 5:return time_ms(native,expected);default:return time_ms(native_lut,expected);}};
    std::array<std::vector<double>,7> samples;
    for(int i=0;i<7;++i)run(i);
    for(int i=0;i<7;++i)for(int j=0;j<7;++j){int k=i%2?6-j:j;samples[k].push_back(run(k));}
    std::cout<<"\nBenchmark: "<<count<<" independent Rule 110 cell transitions, 7 runs, ms\n"<<"Input and root construction excluded; rule load/compile: "<<load_us<<" us; specialization setup: "<<compile_us<<" us\n"<<"Checksum: "<<expected<<"; node size: "<<sizeof(Node)<<" bytes; arena nodes: "<<a.nodes.size()<<'\n';
    const char* labels[]={"EXA interpreted","EXA bytecode","EXA native JIT","EXA adaptive dispatch","EXA specialized","Native C++ logic","Native C++ LUT"};
    std::cout<<std::fixed<<std::setprecision(3);for(int i=0;i<7;++i)report_samples(labels[i],samples[i]);
    std::cout<<"Native generated functions: "<<e.native_count<<"; code bytes: "<<e.native_bytes<<"; native calls: "<<e.native_calls<<"; proven constant hits: "<<e.direct_hits<<'\n';
}
struct StackResult {uint64_t checksum;size_t slots,live;double setup_us,ms;size_t native_count=0,native_bytes=0,native_calls=0,record_hits=0,group_calls=0;};
uint64_t hash_value(uint64_t hash,unsigned value){return hash*1099511628211ull+value;}
StackResult stack_exa(const std::vector<uint8_t>& ops,Backend backend,bool gc,bool projected=false){
    auto setup=std::chrono::steady_clock::now();Arena a;Engine e(a,backend);
    // Unrelated systems exist in the same controller; relevant rules are last.
    for(int i=0;i<32;++i)e.add(p(a,"Other"+std::to_string(i),{v(0)}),v(0));
    e.add(p(a,"Tick",{v(0),p(a,"Push",{v(1)})}),p(a,"Result",{p(a,"Cons",{v(1),v(0)}),p(a,"None")}));
    e.add(p(a,"Tick",{p(a,"Cons",{v(0),v(1)}),p(a,"Pop")}),p(a,"Result",{v(1),v(0)}));
    e.add(p(a,"Tick",{p(a,"Nil"),p(a,"Pop")}),p(a,"Result",{p(a,"Nil"),p(a,"None")}));
    Id zero=a.atom("0"),one=a.atom("1"),none=a.atom("None"),nil=a.atom("Nil"),state=nil;
    std::array<Id,3> commands{a.term("Push",{zero}),a.term("Push",{one}),a.atom("Pop")};Sym tick=a.symbol("Tick"),result_tag=a.symbol("Result");
    auto start=std::chrono::steady_clock::now();uint64_t hash=0;
    for(size_t i=0;i<ops.size();++i){
        Id args[]={state,commands[ops[i]]};Id value;
        if(projected){auto output=e.project(tick,args,2,result_tag,2);if(!output)throw std::runtime_error("stack projected rule missing");state=(*output)[0];value=(*output)[1];}
        else {auto result=e.rewrite(a.make(tick,args,2));if(!result)throw std::runtime_error("stack rule missing");Node out=a.nodes[*result];state=out.args[0];value=out.args[1];}
        hash=hash_value(hash,value==none?0:value==zero?1:2);
        if(gc&&(i+1)%1024==0)a.collect({state,commands[0],commands[1],commands[2]});
    }
    while(state!=nil){Node n=a.nodes[state];hash=hash_value(hash,n.args[0]==zero?1:2);state=n.args[1];}hash=hash_value(hash,3);
    auto end=std::chrono::steady_clock::now();return {hash,a.nodes.size(),a.live(),std::chrono::duration<double,std::micro>(start-setup).count(),std::chrono::duration<double,std::milli>(end-start).count(),e.native_count,e.native_bytes,e.native_calls,a.record_hits,e.group_calls};
}
StackResult stack_native(const std::vector<uint8_t>& ops){
    auto setup=std::chrono::steady_clock::now();std::vector<uint8_t> stack;stack.reserve(64);auto start=std::chrono::steady_clock::now();uint64_t hash=0;
    for(auto op:ops){unsigned output=0;if(op<2)stack.push_back(op);else if(!stack.empty()){output=stack.back()+1;stack.pop_back();}hash=hash_value(hash,output);}
    while(!stack.empty()){hash=hash_value(hash,stack.back()+1);stack.pop_back();}hash=hash_value(hash,3);
    auto end=std::chrono::steady_clock::now();return {hash,0,0,std::chrono::duration<double,std::micro>(start-setup).count(),std::chrono::duration<double,std::milli>(end-start).count()};
}
void stack_benchmark(size_t count){
    std::vector<uint8_t> ops(count);uint32_t rng=1234567;size_t depth=0;
    for(auto& op:ops){uint32_t n=random_step(rng);op=depth==64?2:depth==0?uint8_t(n&1):(n&1)?2:uint8_t((n>>1)&1);if(op==2)--depth;else ++depth;}
    auto expected=stack_native(ops).checksum;
    auto run=[&](int mode){auto r=mode==6?stack_native(ops):stack_exa(ops,mode==0?Backend::Interpreted:(mode==3||mode==5)?Backend::Native:Backend::Compiled,mode!=2,mode==4||mode==5);
        if(r.checksum!=expected)throw std::runtime_error("stack benchmark checksum mismatch");
        benchmark_sink=r.checksum;return r;};
    std::array<std::vector<double>,7> samples,setups;std::array<StackResult,7> last{};
    for(int i=0;i<7;++i)run(i);
    for(int i=0;i<7;++i)for(int j=0;j<7;++j){int k=i%2?6-j:j;last[k]=run(k);samples[k].push_back(last[k].ms);setups[k].push_back(last[k].setup_us);}
    std::cout<<"\nStateful benchmark: "<<count<<" stack transactions, 35 rules, 7 runs, ms\n"<<"Same push/pop sequence and rolling checksum; term construction, adaptive compilation and periodic GC included.\n"<<"Checksum: "<<expected<<'\n';
    const char* names[]={"EXA interpreted + GC","EXA bytecode + GC","EXA bytecode no GC","EXA native + GC","EXA projected bytecode","EXA projected native","Native C++ stack"};
    for(int i=0;i<7;++i){report_samples(names[i],samples[i]);std::sort(setups[i].begin(),setups[i].end());std::cout<<"    setup median="<<setups[i][3]<<" us";if(i!=6)std::cout<<"; arena slots="<<last[i].slots<<"; live="<<last[i].live<<"; slot storage="<<last[i].slots*sizeof(Node)<<" bytes";if(i==3||i==5)std::cout<<"; native functions="<<last[i].native_count<<"; code bytes="<<last[i].native_bytes<<"; native calls="<<last[i].native_calls<<"; hot record hits="<<last[i].record_hits<<"; grouped calls="<<last[i].group_calls;std::cout<<'\n';}
}
void chain_benchmark(size_t repeats){
    Arena a;Engine e(a);for(int i=0;i<32;++i)e.add(p(a,"State"+std::to_string(i)),p(a,"State"+std::to_string(i+1)));
    Id start=a.atom("State0"),end=a.atom("State32");uint64_t expected=uint64_t(end)*repeats;
    auto run=[&](Backend b){e.backend=b;return time_ms([&](){uint64_t sum=0;for(size_t i=0;i<repeats;++i)sum+=e.normalize(start);return sum;},expected);};
    std::vector<double> bytecode,fused;run(Backend::Compiled);run(Backend::Native);
    for(int i=0;i<7;++i){if(i%2){fused.push_back(run(Backend::Native));bytecode.push_back(run(Backend::Compiled));}else{bytecode.push_back(run(Backend::Compiled));fused.push_back(run(Backend::Native));}}
    std::cout<<"\nChain benchmark: "<<repeats<<" normalizations of a 32-rule terminating chain, hot cache\n";
    report_samples("EXA bytecode",bytecode);report_samples("EXA fused",fused);std::cout<<"Logical fused steps: "<<e.fused_steps<<'\n';
}
#include "scheduler_tests.hpp"
#include "concurrency_tests.hpp"
#include "parallel_tests.hpp"
#include "batch_tests.hpp"
#include "adaptive_tests.hpp"
#include "feature09_tests.hpp"
#include "feature091_tests.hpp"
#include "feature092_tests.hpp"
#include "perf10_tests.hpp"
#include "modifier_tests.hpp"
#include "source.hpp"
#include "language_tests.hpp"
#include "modifier_concurrent_tests.hpp"
#include "semantic141_tests.hpp"
// Text input: rule <pattern> => <replacement>, run <ground term>.
struct ModuleAccess{
    std::map<std::string,std::set<std::string>> exports,hidden;
    void check(const std::string& scope,const std::string& symbol)const{
        auto i=symbol.rfind('.');if(i==std::string::npos)return;
        auto owner=symbol.substr(0,i),name=symbol.substr(i+1);
        if(owner==scope)return;
        auto h=hidden.find(owner);if(h!=hidden.end()&&h->second.count(name))throw std::runtime_error("private module symbol "+symbol);
        auto e=exports.find(owner);if(e!=exports.end()&&!e->second.count(name))throw std::runtime_error("unexported module symbol "+symbol);
    }
};
struct Parser {
    Arena& a; const std::string& line; size_t pos=0;
    std::unordered_map<std::string,int> variables;
    std::string module;const ModuleAccess* access=nullptr;Slots* slots=nullptr;
    Parser(Arena& arena,const std::string& input,const std::string& scope={},const ModuleAccess* visibility=nullptr,Slots* runtime_slots=nullptr):a(arena),line(input),module(scope),access(visibility),slots(runtime_slots){}
    void ws(){while(pos<line.size()&&std::isspace(static_cast<unsigned char>(line[pos])))++pos;}
    bool eat(const std::string& token){ws();if(line.compare(pos,token.size(),token)==0){
        if(!token.empty()&&std::isalpha(static_cast<unsigned char>(token.back()))&&pos+token.size()<line.size()){
            unsigned char c=line[pos+token.size()];if(std::isalnum(c)||c=='_'||c=='.')return false;
        }
        pos+=token.size();return true;}return false;}
    std::string name(){ws();size_t start=pos;if(pos+1<line.size()&&line[pos]=='-'&&std::isdigit(static_cast<unsigned char>(line[pos+1])))++pos;while(pos<line.size()&&(std::isalnum(static_cast<unsigned char>(line[pos]))||line[pos]=='_'||line[pos]=='.'||((line[pos]=='-'||line[pos]=='+')&&pos>start&&(line[pos-1]=='.'||line[pos-1]=='e'||line[pos-1]=='E')&&pos+1<line.size()&&std::isdigit(static_cast<unsigned char>(line[pos+1])))))++pos;if(start==pos)throw std::runtime_error("expected symbol");return line.substr(start,pos-start);}
    Expr expr(unsigned depth=0,bool literal=false){if(depth>64)throw std::runtime_error("expression too deep");if(eat("$")){auto n=name();auto r=variables.emplace(n,static_cast<int>(variables.size()));if(variables.size()>16)throw std::runtime_error("too many pattern captures");return v(r.first->second);}
        Expr x{-1,symbol(literal),{}};if(eat("(")){if(!eat(")")){do{if(x.args.size()>=4)throw std::runtime_error("arity exceeds four");x.args.push_back(expr(depth+1,(a.labels[x.tag]=="Compute"&&x.args.empty())||a.labels[x.tag]=="Bool"));}while(eat(","));if(!eat(")"))throw std::runtime_error("expected )");}}return x;}
    Sym symbol(bool literal=false){
        auto text=name();
        static const std::set<std::string> protocol{"Resume","Commit","ResumeTxn","CommitTxn","TxnCons","TxnNil","Yield","Wait","After","Done","Fork","Join","Joined","JoinFailed","World","Expand","Branch","Rank","Pulse","Count","Compute","Int","Float","Bool","Gate","Check","True","False"};
        static const std::set<std::string> builtin_literals{"add","sub","mul","div","eq","ne","lt","le","gt","ge","and","or","xor","true","false"};
        if(!(literal&&builtin_literals.count(text))&&!module.empty()&&text.find('.')==std::string::npos&&!protocol.count(text)&&!std::isdigit(static_cast<unsigned char>(text.front()))&&text.front()!='-')text=module+"."+text;
        if(access&&!Arena::scalar_name(text))access->check(module,text);
        return a.symbol(text);
    }
    bool more(){ws();return pos<line.size()&&line[pos]!='#';}
    size_t number(size_t maximum=1000000){
        auto text=name();if(text.find_first_not_of("0123456789")!=std::string::npos)throw std::runtime_error("expected unsigned integer");size_t used=0;auto n=std::stoull(text,&used);if(used!=text.size()||n>maximum)throw std::runtime_error("number out of range");return static_cast<size_t>(n);
    }
    int64_t integer(){return Searches::integer(name());}
    std::string quoted(){
        ws();if(pos==line.size()||line[pos++]!='"')throw std::runtime_error("expected quoted string");
        std::string out;
        while(pos<line.size()){
            char c=line[pos++];if(c=='"')return out;
            if(c=='\\'){if(pos==line.size())throw std::runtime_error("invalid string escape");c=line[pos++];if(c=='n')c='\n';else if(c=='t')c='\t';else if(c!='"'&&c!='\\')throw std::runtime_error("unknown string escape");}
            out+=c;if(out.size()>1000000)throw std::runtime_error("string budget");
        }
        throw std::runtime_error("unterminated string");
    }
    void end(){ws();if(pos<line.size()&&line[pos]!='#')throw std::runtime_error("unexpected trailing input");}
    // Ground values may share a previously named slot via @name.
    // Pattern parsing remains separate, so a reference cannot enter a rule.
    Id value(unsigned depth=0,bool literal=false){
        if(depth>64)throw std::runtime_error("expression too deep");
        if(eat("@")){if(!slots)throw std::runtime_error("slot references unavailable");return slots->get(name());}
        if(eat("$"))throw std::runtime_error("ground value cannot contain pattern variable");
        auto tag=symbol(literal);std::array<Id,4> args{};size_t n=0;
        if(eat("(")&&!eat(")")){
            do{if(n==args.size())throw std::runtime_error("arity exceeds four");args[n]=value(depth+1,(a.labels[tag]=="Compute"&&n==0)||a.labels[tag]=="Bool");++n;}while(eat(","));
            if(!eat(")"))throw std::runtime_error("expected )");
        }
        return a.make(tag,args.data(),n);
    }
    Id ground(const Expr& x){if(x.var>=0)throw std::runtime_error("run requires ground term");std::vector<Id> child;for(const auto& c:x.args)child.push_back(ground(c));return a.make(x.tag,child);}
};
#include "commands09.hpp"
void run_file(const std::string& path,Backend backend=Backend::Adaptive,std::optional<std::filesystem::path> files={},std::optional<uint16_t> port={},const std::vector<std::pair<std::string,std::string>>& adapter_paths={},const std::string& endpoint="127.0.0.1"){
    std::vector<std::unique_ptr<DynamicAdapter>> adapters;
    Arena a;Engine e(a,backend);Slots slots{e,{}};Frontier frontier(slots);Batches batches(e);Extensions09 ext(slots,frontier,batches,files,port,endpoint);
    for(auto& item:adapter_paths){auto lib=std::make_unique<DynamicAdapter>(item.second);ext.systems.register_adapter(item.first,lib->callback);adapters.push_back(std::move(lib));}
    std::set<std::filesystem::path> loaded,active;ModuleAccess visibility;
    std::function<void(std::filesystem::path)> load=[&](std::filesystem::path source){
      source=std::filesystem::canonical(source);
      if(active.count(source))throw std::runtime_error("cyclic import");
      if(loaded.count(source))return;
      if(active.size()>=32||loaded.size()>=256)throw std::runtime_error("import budget exhausted");
      active.insert(source);
      std::ifstream in(source);if(!in)throw std::runtime_error("cannot open "+source.string());
      std::string scope;size_t line_number=0;bool autobatch=false;
      std::vector<SourceInstruction> instructions;
      try{SourceReader reader(in);instructions=reader.read();}catch(const std::exception& error){throw std::runtime_error(source.string()+":"+error.what());}
      std::unordered_map<size_t,size_t> loop_counts;size_t executed=0;
      for(size_t pc=0;pc<instructions.size();){auto& instruction=instructions[pc];line_number=instruction.line;Parser p(a,instruction.text,scope,&visibility,&slots);
        try{
        if(++executed>1000000)throw std::runtime_error("source execution budget exhausted");
        using Op=SourceInstruction::Op;
        if(instruction.op==Op::Jump){pc=static_cast<size_t>(static_cast<std::ptrdiff_t>(pc)+instruction.jump);continue;}
        auto command=p.name();
        if(instruction.op==Op::Route||instruction.op==Op::Until){
            auto value=p.value();if(!p.eat("is"))throw std::runtime_error("expected is");
            auto pattern=p.expr();if(p.variables.size()>16)throw std::runtime_error("too many pattern captures");
            size_t cap=0;
            if(instruction.op==Op::Until){if(!p.eat("within"))throw std::runtime_error("expected within ITERATIONS");cap=p.number(100000);}
            p.end();auto resolved=e.normalize(value);Engine::Bindings bindings;bindings.fill(NONE);
            bool matches=e.match(pattern,resolved,bindings);
            if(instruction.op==Op::Until){
                if(matches){loop_counts.erase(pc);pc+=instruction.jump;}
                else{auto& iterations=loop_counts[pc];if(iterations>=cap)throw std::runtime_error("until iteration budget exhausted");++iterations;++pc;}
            }else pc=matches?pc+1:pc+instruction.jump;
            ext.modifiers.maintenance();continue;
        }
        if(command=="module"){scope=p.name();p.end();if(scope=="global")scope.clear();}
        else if(command=="import"){auto file=p.quoted();p.end();load(source.parent_path()/file);}
        else if(command=="export"||command=="private"){
            if(scope.empty())throw std::runtime_error("module declaration required");
            auto& names=command=="export"?visibility.exports[scope]:visibility.hidden[scope];
            do{auto symbol=p.name();if(symbol.find('.')!=std::string::npos)throw std::runtime_error("expected local name");names.insert(symbol);}while(p.eat(","));p.end();
        }
        else if(command=="rule"){
            auto lhs=p.expr();std::vector<std::pair<int,int>> guards;std::vector<std::pair<int,Expr>> constants;
            if(p.eat("when")){
                do{
                    if(!p.eat("$"))throw std::runtime_error("expected guard variable");
                    auto x=p.name();
                    if(!p.variables.count(x))throw std::runtime_error("unbound guard variable");
                    if(p.eat("is")){
                        auto pattern=p.expr();if(Depth::variables(pattern))throw std::runtime_error("ground guard required");
                        constants.emplace_back(p.variables.at(x),std::move(pattern));
                    }else{
                        if(!p.eat("==")||!p.eat("$"))throw std::runtime_error("expected equality or ground guard");
                        auto y=p.name();if(!p.variables.count(y))throw std::runtime_error("unbound guard variable");
                        guards.emplace_back(p.variables.at(x),p.variables.at(y));
                    }
                }while(p.eat(","));
            }
            if(!p.eat("=>"))throw std::runtime_error("expected =>");
            auto rhs=p.expr();p.end();
            if(!guards.empty()||!constants.empty()){
                std::array<int,16> parent{};for(int i=0;i<16;++i)parent[i]=i;
                auto find=[&](int x){while(parent[x]!=x)x=parent[x];return x;};
                for(auto guard:guards)parent[find(guard.second)]=find(guard.first);
                std::map<int,Expr> fixed;
                for(auto& c:constants){auto id=find(c.first);auto it=fixed.find(id);if(it!=fixed.end()&&!expr_equal(it->second,c.second))throw std::runtime_error("conflicting guards");fixed[id]=c.second;}
                auto convert=[&](auto&& self,Expr& x)->void{if(x.var>=0){x.var=find(x.var);auto it=fixed.find(x.var);if(it!=fixed.end())x=it->second;}else for(auto& c:x.args)self(self,c);};
                convert(convert,lhs);convert(convert,rhs);
            }
            e.add(std::move(lhs),std::move(rhs));frontier.rule_added();
        }
        else if(command=="run"||command=="step"){auto root=p.value();size_t budget=1000;if(command=="run"&&p.eat("within"))budget=p.number(1000000);p.end();auto result=command=="run"?e.normalize(root,budget):e.step(root).value_or(root);std::cout<<a.show(result)<<'\n';}
        else if(command=="resolve"){
            auto name=p.name();if(!p.eat("="))throw std::runtime_error("expected =");auto value=p.value();
            size_t budget=1000;if(p.eat("within"))budget=p.number(1000000);p.end();
            slots.set(name,e.normalize(value,budget));
        }
        else if(command=="assert"){
            auto value=p.value();if(!p.eat("is"))throw std::runtime_error("expected is");auto pattern=p.expr();
            if(p.variables.size()>16)throw std::runtime_error("too many pattern captures");
            p.end();Engine::Bindings bindings;bindings.fill(NONE);
            if(!e.match(pattern,e.normalize(value),bindings))throw std::runtime_error("assertion failed");
            std::cout<<"assert passed\n";
        }
        else if(command=="expect"){
            auto name=p.name();if(!p.eat("=="))throw std::runtime_error("expected ==");
            auto term=p.value();p.end();if(!a.equal(slots.get(name),term))throw std::runtime_error("expectation failed for "+name);
            std::cout<<"expect "+name+" passed"<<'\n';
        }
        else if(command=="set"){
            auto name=p.name();if(!p.eat("="))throw std::runtime_error("expected =");auto value=p.value();p.end();
            (void)slots.get(name);slots.set(name,value);
        }
        else if(command=="slot"){auto name=p.name();if(!p.eat("="))throw std::runtime_error("expected =");auto expression=p.value();p.end();slots.set(name,expression);}
        else if(command=="autobatch"){auto mode=p.name();p.end();if(mode!="on"&&mode!="off")throw std::runtime_error("expected on or off");autobatch=mode=="on";}
        else if(command=="apply"&&autobatch&&!e.intrinsics&&e.backend!=Backend::Interpreted){
            auto name=p.name();p.end();std::vector<std::string> names{name};std::vector<Id> roots{slots.get(name)};
            std::set<std::string> used{name};
            while(names.size()<64){
                if(pc+1>=instructions.size()||instructions[pc+1].op!=Op::Plain)break;
                const auto& next=instructions[pc+1].text;
                bool accepted=false;
                try{Parser look(a,next,scope,&visibility);if(look.name()=="apply"){auto slot=look.name();look.end();
                    if(!used.count(slot)&&slots.values.count(slot)){used.insert(slot);names.push_back(slot);roots.push_back(slots.get(slot));accepted=true;}
                }}catch(const std::exception&){}
                if(!accepted)break;
                ++pc;
            }
            FusedBatch plan(e);plan.plan(roots,1,frontier.pool().lanes);
            for(size_t j=0;j<names.size();++j){slots.set(names[j],plan.get(j));std::cout<<a.show(slots.get(names[j]))<<'\n';}
        }
        else if(command=="apply"||command=="reduce"||command=="show"){auto name=p.name();p.end();if(command=="apply")slots.apply(name);else if(command=="reduce")slots.reduce(name);std::cout<<a.show(slots.get(name))<<'\n';}
        else if(command=="exchange"){auto first=p.name(),second=p.name();p.end();std::cout<<(slots.exchange(first,second)?"committed":"no match")<<'\n';}
        else if(command=="spawn"||command=="thread"||command=="transaction"||command=="threadtransaction"){
            auto name=p.name();if(!p.eat("="))throw std::runtime_error("expected =");auto expression=p.value();std::vector<std::string> deps;
            p.ws();if(p.pos<p.line.size()&&p.line[p.pos]!='#'){
                if(p.name()!="on")throw std::runtime_error("expected on");
                do{deps.push_back(p.name());}while(p.eat(","));
            }
            p.end();frontier.spawn(name,expression,std::move(deps),command=="thread"||command=="threadtransaction",command=="transaction"||command=="threadtransaction");
        }
        else if(command=="workers"){
            auto value=p.name();if(value.find_first_not_of("0123456789")!=std::string::npos)throw std::runtime_error("expected unsigned integer");size_t used=0;auto count=std::stoull(value,&used);
            if(used!=value.size()||count<1||count>8)throw std::runtime_error("workers must be 1..8");
            p.end();frontier.workers(static_cast<size_t>(count));
        }
        else if(command=="batch"||command=="batchrepeat"){
            auto name=p.name();if(!p.eat("="))throw std::runtime_error("expected =");
            std::vector<Id> items;
            if(command=="batchrepeat"){
                auto n=p.name();if(n.find_first_not_of("0123456789")!=std::string::npos)throw std::runtime_error("expected unsigned integer");size_t used=0;auto count=std::stoull(n,&used);
                if(used!=n.size()||count>BatchExecutor::MAX_ITEMS)throw std::runtime_error("invalid batch count");
                auto item=p.value();items.assign(static_cast<size_t>(count),item);
            }else{
                if(!p.eat("["))throw std::runtime_error("expected [");
                if(!p.eat("]")){do{
                    if(items.size()==BatchExecutor::MAX_ITEMS)throw std::runtime_error("batch item budget exceeded");
                    items.push_back(p.value());
                }while(p.eat(","));if(!p.eat("]"))throw std::runtime_error("expected ]");}
            }
            p.end();batches.set(name,std::move(items));
        }
        else if(command=="batchapply"){
            auto name=p.name(),dest=name;p.ws();
            if(p.pos<p.line.size()&&p.line[p.pos]!='#'){if(p.name()!="into")throw std::runtime_error("expected into");dest=p.name();}
            p.end();ext.modifiers.batch(name,dest);std::cout<<batches.stats()<<'\n';
        }
        else if(command=="batchpush"||command=="batchpushslot"){
            auto name=p.name();auto item=command=="batchpush"?p.value():slots.get(p.name());p.end();batches.push(name,item);
        }
        else if(command=="batchsize"){
            auto name=p.name();if(!p.eat("into"))throw std::runtime_error("expected into");auto dest=p.name();p.end();
            slots.set(dest,a.atom("I64."+std::to_string(batches.get(name).size())));
        }
        else if(command=="batchget"||command=="batchset"){
            auto name=p.name();size_t index;
            if(p.eat("@")){
                auto id=e.normalize(slots.get(p.name()));const auto& node=a.nodes[id];const auto& label=a.labels[node.tag];
                if(node.arity||label.rfind("I64.",0)!=0)throw std::runtime_error("batch index requires I64");
                auto value=Searches::integer(label.substr(4));if(value<0||uint64_t(value)>=batches.get(name).size())throw std::runtime_error("batch index out of range");index=static_cast<size_t>(value);
            }else index=p.number(BatchExecutor::MAX_ITEMS);
            if(index>=batches.get(name).size())throw std::runtime_error("batch index out of range");
            if(command=="batchset"){if(!p.eat("="))throw std::runtime_error("expected =");auto item=p.value();p.end();batches.replace(name,index,item);}
            else{if(p.name()!="into")throw std::runtime_error("expected into");auto dest=p.name();p.end();slots.set(dest,batches.get(name)[index]);}
        }
        else if(command=="batchshow"){
            auto name=p.name();size_t limit=32;p.ws();
            if(p.pos<p.line.size()&&p.line[p.pos]!='#'){auto n=p.name();if(n.find_first_not_of("0123456789")!=std::string::npos)throw std::runtime_error("expected unsigned integer");size_t used=0;auto count=std::stoull(n,&used);
                if(used!=n.size()||count>BatchExecutor::MAX_ITEMS)throw std::runtime_error("invalid batch display count");
                limit=static_cast<size_t>(count);}
            p.end();std::cout<<batches.describe(name,limit)<<'\n';
        }
        else if(command=="batchdrop"){auto name=p.name();p.end();batches.drop(name);}
        else if(command=="batchstats"){p.end();std::cout<<batches.stats()<<'\n';}
        else if(command=="depth"||command=="depthslot"){
            Depth depth(e,frontier.worker_limit>1?&frontier.pool().lanes:nullptr);std::string name;Id root=NONE;
            if(command=="depthslot")name=p.name();else root=p.value();
            if(p.name()!="until")throw std::runtime_error("expected until");
            auto goal=p.expr();std::optional<Expr> replacement;
            if(p.eat("=>"))replacement=p.expr();
            bool expand=false;size_t budget=1000,levels=512;
            auto number=[&](size_t maximum){auto value=p.name();if(value.find_first_not_of("0123456789")!=std::string::npos)throw std::runtime_error("expected unsigned integer");size_t used=0;auto n=std::stoull(value,&used);if(used!=value.size()||n>maximum)throw std::runtime_error("invalid depth limit");return static_cast<size_t>(n);};
            for(;;){p.ws();if(p.pos==p.line.size()||p.line[p.pos]=='#')break;
                auto option=p.name();
                if(option=="expand")expand=true;
                else if(option=="within")budget=number(1000000);
                else if(option=="levels")levels=number(512);
                else throw std::runtime_error("unknown depth option");
            }
            p.end();
            if(replacement&&(command!="depthslot"||expand))throw std::runtime_error("depth replacement requires structural depthslot");
            if(command=="depthslot")root=slots.get(name);
            auto result=replacement?depth.edit(slots,name,goal,*replacement,budget,levels):depth.search(root,goal,expand,budget,levels);
            std::cout<<depth.describe(result)<<'\n';
        }
        else if(command=="pump"){
            p.ws();size_t budget=1000;
            if(p.pos<p.line.size()&&p.line[p.pos]!='#'){auto value=p.name();if(value.find_first_not_of("0123456789")!=std::string::npos)throw std::runtime_error("expected unsigned integer");size_t used=0;auto n=std::stoull(value,&used);if(used!=value.size()||n>1000000)throw std::runtime_error("pump budget must be 0..1000000");budget=static_cast<size_t>(n);}
            p.end();auto result=frontier.pump(budget);ext.tape.verify("pump "+std::to_string(budget),std::to_string(result.turns)+":"+std::to_string(result.tick)+":"+std::to_string(result.idle));std::cout<<"pump turns="<<result.turns<<" tick="<<result.tick<<" "<<(result.idle?"idle":"pending")<<'\n';
        }
        else if(command=="task"||command=="wake"||command=="cancel"||command=="forget"){
            auto name=p.name();p.end();auto id=frontier.lookup(name);
            if(command=="task")std::cout<<frontier.describe(id)<<'\n';
            else if(command=="wake")std::cout<<(frontier.wake(id)?"woken":"no change")<<'\n';
            else if(command=="cancel")std::cout<<(frontier.cancel(id)?"cancelled":"no change")<<'\n';
            else frontier.forget(id);
        }
        else if(command=="policy"){p.end();std::cout<<(e.automatic()?e.policy().summary():"adaptive disabled (explicit backend)")<<'\n';}
        else if(command=="policyreset"){p.end();if(e.automatic())e.policy().reset();}
        else if(command=="frontier"){p.end();std::cout<<frontier.summary()<<'\n';}
        else if(command=="tasks"){p.end();for(size_t i=0;i<frontier.tasks.size();++i)if(!frontier.tasks[i].name.empty())std::cout<<frontier.describe(i)<<'\n';}
        else if(ext.command(command,p)){}
        else throw std::runtime_error("unknown EXA command");
        ext.modifiers.maintenance();++pc;}
        catch(const std::exception& error){throw std::runtime_error(source.string()+":"+std::to_string(line_number)+": "+error.what());}
      }
      active.erase(source);loaded.insert(source);
    };load(path);
}
int main(int argc,char** argv){try{
    if(argc>=3){
        std::string mode=argv[1];
        if(mode=="--run"||mode=="--adaptive"||mode=="--native"||mode=="--interpret"||mode=="--bytecode"){
            std::optional<std::filesystem::path> files;
            std::optional<uint16_t> port;std::string endpoint="127.0.0.1";std::vector<std::pair<std::string,std::string>> adapters;
            for(int i=3;i<argc;){
                std::string flag=argv[i++];
                if(flag=="--allow-files"&&i<argc)files=argv[i++];
                else if(flag=="--allow-loopback"&&i<argc){size_t used=0;std::string v=argv[i++];auto p=std::stoul(v,&used);if(!p||p>65535||used!=v.size())throw std::runtime_error("invalid port");port=static_cast<uint16_t>(p);}
                else if(flag=="--allow-tcp"&&i+1<argc){endpoint=argv[i++];size_t used=0;std::string v=argv[i++];auto p=std::stoul(v,&used);if(!p||p>65535||used!=v.size())throw std::runtime_error("invalid port");port=static_cast<uint16_t>(p);}
                else if(flag=="--adapter"&&i+1<argc){std::string name=argv[i++];adapters.emplace_back(name,argv[i++]);}
                else throw std::runtime_error("invalid capability option");
            }
            run_file(argv[2],mode=="--native"?Backend::Native:mode=="--bytecode"?Backend::Compiled:mode=="--interpret"?Backend::Interpreted:Backend::Adaptive,files,port,adapters,endpoint);return 0;
        }
    }
    if(argc>2)throw std::runtime_error("usage: exa [benchmark_count|--test|--run file|--adaptive file|--native file|--bytecode file|--interpret file] [--allow-files ROOT] [--allow-loopback PORT] [--adapter NAME PATH]");
    demos();differential_tests();performance_tests();scheduler_tests();concurrency_tests();parallel_tests();batch_tests();adaptive_tests();feature09_tests();feature091_tests();feature092_tests();perf10_tests();modifier_tests();language_tests();modifier_concurrent_tests();semantic141_tests();if(argc==2&&std::string(argv[1])=="--test")return 0;
    size_t n=argc==2?std::stoull(argv[1]):1000000;if(n<1||n>20000000)throw std::runtime_error("benchmark count must be 1..20000000");benchmark(n);stack_benchmark(std::min<size_t>(n,100000));chain_benchmark(std::min<size_t>(n,20000));scheduler_benchmark(n);concurrency_benchmark(n);parallel_benchmark(n);batch_benchmark(n);adaptive_benchmark(n);modifier_benchmark();modifier_concurrent_benchmark();
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
