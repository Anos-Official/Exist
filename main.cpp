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
#include <unordered_map>
#include <vector>
using Id=uint32_t; using Sym=uint32_t;
constexpr Id NONE=UINT32_MAX;
struct Node { Sym tag; uint8_t arity; std::array<Id,4> args{}; };
struct Arena {
    std::vector<Node> nodes;
    std::vector<Id> free_ids;
    std::unordered_map<std::string,Sym> names;
    std::vector<std::string> labels;
    std::unordered_map<Sym,Id> atoms;
    Sym symbol(const std::string& name) {
        if(auto i=names.find(name);i!=names.end()) return i->second;
        if(labels.size()>=NONE) throw std::runtime_error("symbol limit");
        Sym s=static_cast<Sym>(labels.size()); labels.push_back(name); names.emplace(name,s); return s;
    }
    bool valid(Id id) const {return id<nodes.size() && nodes[id].tag!=NONE;}
    Id make(Sym s,const Id* args,size_t count) {
        if(count>4 || s>=labels.size()) throw std::runtime_error("invalid node");
        for(size_t i=0;i<count;++i) if(!valid(args[i])) throw std::runtime_error("invalid child");
        if(!count) if(auto i=atoms.find(s);i!=atoms.end()) return i->second;
        Node n{s,static_cast<uint8_t>(count),{}};
        for(size_t i=0;i<count;++i)n.args[i]=args[i];
        Id id;
        if(!free_ids.empty()){id=free_ids.back();free_ids.pop_back();nodes[id]=n;}
        else {if(nodes.size()>=1000000)throw std::runtime_error("arena node budget exhausted");id=static_cast<Id>(nodes.size());nodes.push_back(n);}
        if(!count)atoms.emplace(s,id);
        return id;
    }
    Id make(Sym s,const std::vector<Id>& args={}){return make(s,args.data(),args.size());}
    size_t live()const{return nodes.size()-free_ids.size();}
    // Explicit safe-point collection. All externally retained roots must be supplied.
    size_t collect(const std::vector<Id>& roots){
        std::vector<uint8_t> marked(nodes.size());std::vector<Id> work;
        auto mark=[&](Id id){if(!valid(id))throw std::runtime_error("invalid GC root");if(!marked[id]){marked[id]=1;work.push_back(id);}};
        for(auto r:roots)mark(r);
        for(auto& pair:atoms)mark(pair.second);
        while(!work.empty()){Id id=work.back();work.pop_back();const auto& n=nodes[id];for(size_t i=0;i<n.arity;++i)mark(n.args[i]);}
        size_t reclaimed=0;
        for(size_t i=0;i<nodes.size();++i)if(!marked[i]&&nodes[i].tag!=NONE){nodes[i].tag=NONE;free_ids.push_back(static_cast<Id>(i));++reclaimed;}
        return reclaimed;
    }
    Id atom(const std::string& s) {return make(symbol(s));}
    Id term(const std::string& s,std::initializer_list<Id> a) {return make(symbol(s),a);}
    std::string show(Id id,unsigned depth=0) const {
        if(depth>512)throw std::runtime_error("display depth budget exhausted");
        const Node& n=nodes.at(id); std::string out=labels.at(n.tag);
        if(n.arity) {out+='(';for(int i=0;i<n.arity;++i){if(i)out+=", ";out+=show(n.args[i],depth+1);}out+=')';}return out;
    }
    bool equal(Id x,Id y,unsigned depth=0) const {
        if(depth>512)throw std::runtime_error("equality depth budget exhausted");
        if(x==y)return true;
        const Node& a=nodes.at(x);const Node& b=nodes.at(y);
        if(a.tag!=b.tag||a.arity!=b.arity)return false;
        for(int i=0;i<a.arity;++i)if(!equal(a.args[i],b.args[i],depth+1))return false;
        return true;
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
    std::optional<Id> execute(Arena& a,Id root,std::array<Id,MAX_REGS>& regs)const{
        regs[0]=root;
        for(const auto& t:tests){
            if(t.op==MatchOp::Equal){if(!a.equal(regs[t.src],regs[t.other]))return {};continue;}
            const Node& n=a.nodes[regs[t.src]];
            if(n.tag!=t.tag||n.arity!=t.arity)return {};
            for(size_t i=0;i<t.arity;++i)regs[t.other+i]=n.args[i];
        }
        for(const auto& b:builds){
            if(b.constant!=NONE){regs[b.dest]=b.constant;continue;}
            std::array<Id,4> args;for(size_t i=0;i<b.arity;++i)args[i]=regs[b.args[i]];
            regs[b.dest]=a.make(b.tag,args.data(),b.arity);
        }
        return regs[result];
    }
};
enum class Backend {Compiled,Interpreted};
struct Engine {
    Arena& a; Backend backend;
    std::vector<Rule> rules;
    std::vector<CompiledRule> code;
    std::unordered_map<uint64_t,std::vector<size_t>> index;
    std::vector<size_t> wildcards;
    std::array<Id,MAX_REGS> scratch{};
    // Bounded shape cache: only skips rules whose immediate literal child
    // patterns cannot match. Deep tests and repeated variables still execute.
    struct CacheEntry {bool valid=false;std::array<uint64_t,5> shape{};std::vector<size_t> candidates;};
    std::array<CacheEntry,64> cache{};
    using Bindings=std::array<Id,16>;
    explicit Engine(Arena& arena,Backend b=Backend::Compiled):a(arena),backend(b){}
    static uint64_t key(Sym tag,size_t arity){return uint64_t(tag)*5+arity;}
    void add(Expr before,Expr after){
        unsigned bound=0; auto inspect=[&](auto&& self,const Expr& e,bool lhs,unsigned depth)->void {
            if(depth>64)throw std::runtime_error("rule depth budget exhausted");
            if(e.var>=0){if(e.var>=16||!e.args.empty())throw std::runtime_error("invalid variable");unsigned bit=1u<<e.var;if(lhs)bound|=bit;else if(!(bound&bit))throw std::runtime_error("unbound RHS variable");}
            else{if(e.tag>=a.labels.size()||e.args.size()>4)throw std::runtime_error("invalid expression");for(auto& c:e.args)self(self,c,lhs,depth+1);}
        };inspect(inspect,before,true,0);inspect(inspect,after,false,0);
        Rule rule{std::move(before),std::move(after)};
        auto compiled=CompiledRule::compile(a,rule);
        size_t id=rules.size();
        if(rule.before.var>=0)wildcards.push_back(id);
        else index[key(rule.before.tag,rule.before.args.size())].push_back(id);
        rules.push_back(std::move(rule));code.push_back(std::move(compiled));
        for(auto& entry:cache)entry.valid=false;
    }
    bool match(const Expr& e,Id id,Bindings& b)const {
        if(e.var>=0){Id& slot=b[e.var];if(slot==NONE){slot=id;return true;}return a.equal(slot,id);}
        const Node& n=a.nodes.at(id);if(n.tag!=e.tag||n.arity!=e.args.size())return false;
        for(int i=0;i<n.arity;++i)if(!match(e.args[i],n.args[i],b))return false;
        return true;
    }
    Id build(const Expr& e,const Bindings& b){
        if(e.var>=0)return b[e.var];
        std::vector<Id> children;children.reserve(e.args.size());for(auto& c:e.args)children.push_back(build(c,b));return a.make(e.tag,children);
    }
    std::optional<Id> rewrite_interpreted(Id root){
        if(!a.valid(root))throw std::runtime_error("invalid root");
        for(const Rule& rule:rules){Bindings b;b.fill(NONE);if(match(rule.before,root,b))return build(rule.after,b);}return {};
    }
    std::optional<Id> rewrite_compiled(Id root){
        if(!a.valid(root))throw std::runtime_error("invalid root");
        const Node& n=a.nodes[root];auto hit=index.find(key(n.tag,n.arity));
        // Merge root-specific rules and variable-root rules by original insertion order.
        if(wildcards.empty()){
            if(hit==index.end())return {};
            const auto& candidates=hit->second;
            if(candidates.size()<3||candidates.size()>64){
                for(auto i:candidates)if(auto r=code[i].execute(a,root,scratch))return r;
                return {};
            }
            std::array<uint64_t,5> shape{};shape[0]=key(n.tag,n.arity);
            uint64_t hash=shape[0]+1;
            for(size_t i=0;i<n.arity;++i){const auto& child=a.nodes[n.args[i]];shape[i+1]=key(child.tag,child.arity);hash=hash*31+shape[i+1];}
            auto& entry=cache[hash%cache.size()];
            if(!entry.valid||entry.shape!=shape){
                entry.valid=false;entry.shape=shape;entry.candidates.clear();
                for(auto id:candidates){
                    const auto& args=rules[id].before.args;bool possible=true;
                    for(size_t i=0;i<args.size();++i)if(args[i].var<0&&key(args[i].tag,args[i].args.size())!=shape[i+1]){possible=false;break;}
                    if(possible)entry.candidates.push_back(id);
                }
                entry.valid=true;
            }
            for(auto i:entry.candidates)if(auto r=code[i].execute(a,root,scratch))return r;
            return {};
        }
        const std::vector<size_t> empty;const auto& candidates=hit==index.end()?empty:hit->second;
        size_t i=0,j=0;
        while(i<candidates.size()||j<wildcards.size()){
            size_t id=(j==wildcards.size()||(i<candidates.size()&&candidates[i]<wildcards[j]))?candidates[i++]:wildcards[j++];
            if(auto r=code[id].execute(a,root,scratch))return r;
        }return {};
    }
    std::optional<Id> rewrite(Id root){return backend==Backend::Compiled?rewrite_compiled(root):rewrite_interpreted(root);}
    std::optional<Id> step(Id root,unsigned depth=0){
        if(depth>512)throw std::runtime_error("traversal depth budget exhausted");
        if(auto next=rewrite(root))return next;
        Node n=a.nodes.at(root);
        for(int i=0;i<n.arity;++i)if(auto next=step(n.args[i],depth+1)){
            n.args[i]=*next;return a.make(n.tag,n.args.data(),n.arity);
        }return {};
    }
    Id normalize(Id root,size_t limit=1000){for(size_t i=0;i<limit;++i){auto next=step(root);if(!next)return root;root=*next;}throw std::runtime_error("rewrite budget exhausted");}
};
// Stable named slots expose focused operations without scanning other systems.
struct Slots {
    Engine& e;std::unordered_map<std::string,Id> values;
    void set(const std::string& name,Id id){if(!e.a.valid(id))throw std::runtime_error("invalid slot value");values[name]=id;}
    Id get(const std::string& name)const{auto i=values.find(name);if(i==values.end())throw std::runtime_error("unknown slot "+name);return i->second;}
    bool apply(const std::string& name){Id old=get(name);auto next=e.rewrite(old);if(!next)return false;values.at(name)=*next;return true;}
    void reduce(const std::string& name){Id next=e.normalize(get(name));values.at(name)=next;}
    bool exchange(const std::string& first,const std::string& second){
        if(first==second)throw std::runtime_error("exchange requires distinct slots");
        Id x=get(first),y=get(second);
        Id root=e.a.term("World",{x,y});auto next=e.rewrite(root);if(!next)return false;
        Node n=e.a.nodes[*next];
        if(n.tag!=e.a.symbol("World")||n.arity!=2)throw std::runtime_error("exchange must return World with two children");
        // Validate before publishing either value. Single-controller commit.
        values.at(first)=n.args[0];values.at(second)=n.args[1];return true;
    }
    size_t collect(){std::vector<Id> roots;for(const auto& entry:values)roots.push_back(entry.second);return e.a.collect(roots);}
};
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
        auto x=e.rewrite_interpreted(root),y=e.rewrite_compiled(root);
        if(x.has_value()!=y.has_value()||(x&&!a.equal(*x,*y)))throw std::runtime_error("differential mismatch");
    }
    check(true,"2,000 compiled/interpreted differential cases");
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
    auto compiled=[&](){uint64_t s=0;for(auto key:data)s+=kernel.eval(key);return s;};
    auto native=[&](){uint64_t s=0;for(auto key:data)s+=reference(key);return s;};
    auto native_lut=[&](){uint64_t s=0;for(auto key:data)s+=(110u>>key)&1u;return s;};
    auto run=[&](int n){switch(n){case 0:return time_ms(generic,expected);case 1:return time_ms(bytecode,expected);case 2:return time_ms(compiled,expected);case 3:return time_ms(native,expected);default:return time_ms(native_lut,expected);}};
    std::array<std::vector<double>,5> samples;
    for(int i=0;i<5;++i)run(i);
    for(int i=0;i<7;++i)for(int j=0;j<5;++j){int k=i%2?4-j:j;samples[k].push_back(run(k));}
    std::cout<<"\nBenchmark: "<<count<<" independent Rule 110 cell transitions, 7 runs, ms\n"<<"Input and root construction excluded; rule load/compile: "<<load_us<<" us; specialization setup: "<<compile_us<<" us\n"<<"Checksum: "<<expected<<"; node size: "<<sizeof(Node)<<" bytes; arena nodes: "<<a.nodes.size()<<'\n';
    const char* labels[]={"EXA interpreted","EXA bytecode","EXA specialized","Native C++ logic","Native C++ LUT"};
    std::cout<<std::fixed<<std::setprecision(3);for(int i=0;i<5;++i)report_samples(labels[i],samples[i]);
}
struct StackResult {uint64_t checksum;size_t slots,live;double setup_us,ms;};
uint64_t hash_value(uint64_t hash,unsigned value){return hash*1099511628211ull+value;}
StackResult stack_exa(const std::vector<uint8_t>& ops,Backend backend,bool gc){
    auto setup=std::chrono::steady_clock::now();Arena a;Engine e(a,backend);
    // Unrelated systems exist in the same controller; relevant rules are last.
    for(int i=0;i<32;++i)e.add(p(a,"Other"+std::to_string(i),{v(0)}),v(0));
    e.add(p(a,"Tick",{v(0),p(a,"Push",{v(1)})}),p(a,"Result",{p(a,"Cons",{v(1),v(0)}),p(a,"None")}));
    e.add(p(a,"Tick",{p(a,"Cons",{v(0),v(1)}),p(a,"Pop")}),p(a,"Result",{v(1),v(0)}));
    e.add(p(a,"Tick",{p(a,"Nil"),p(a,"Pop")}),p(a,"Result",{p(a,"Nil"),p(a,"None")}));
    Id zero=a.atom("0"),one=a.atom("1"),none=a.atom("None"),nil=a.atom("Nil"),state=nil;
    std::array<Id,3> commands{a.term("Push",{zero}),a.term("Push",{one}),a.atom("Pop")};Sym tick=a.symbol("Tick");
    auto start=std::chrono::steady_clock::now();uint64_t hash=0;
    for(size_t i=0;i<ops.size();++i){
        Id args[]={state,commands[ops[i]]};auto result=e.rewrite(a.make(tick,args,2));if(!result)throw std::runtime_error("stack rule missing");
        Node out=a.nodes[*result];state=out.args[0];Id value=out.args[1];hash=hash_value(hash,value==none?0:value==zero?1:2);
        if(gc&&(i+1)%1024==0)a.collect({state,commands[0],commands[1],commands[2]});
    }
    while(state!=nil){Node n=a.nodes[state];hash=hash_value(hash,n.args[0]==zero?1:2);state=n.args[1];}hash=hash_value(hash,3);
    auto end=std::chrono::steady_clock::now();return {hash,a.nodes.size(),a.live(),std::chrono::duration<double,std::micro>(start-setup).count(),std::chrono::duration<double,std::milli>(end-start).count()};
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
    auto run=[&](int mode){auto r=mode==3?stack_native(ops):stack_exa(ops,mode==0?Backend::Interpreted:Backend::Compiled,mode!=2);
        if(r.checksum!=expected)throw std::runtime_error("stack benchmark checksum mismatch");
        benchmark_sink=r.checksum;return r;};
    std::array<std::vector<double>,4> samples,setups;std::array<StackResult,4> last{};
    for(int i=0;i<4;++i)run(i);
    for(int i=0;i<7;++i)for(int j=0;j<4;++j){int k=i%2?3-j:j;last[k]=run(k);samples[k].push_back(last[k].ms);setups[k].push_back(last[k].setup_us);}
    std::cout<<"\nStateful benchmark: "<<count<<" stack transactions, 35 rules, 7 runs, ms\n"<<"Same push/pop sequence and rolling checksum; term construction and periodic GC included.\n"<<"Checksum: "<<expected<<'\n';
    const char* names[]={"EXA interpreted + GC","EXA bytecode + GC","EXA bytecode no GC","Native C++ stack"};
    for(int i=0;i<4;++i){report_samples(names[i],samples[i]);std::sort(setups[i].begin(),setups[i].end());std::cout<<"    setup median="<<setups[i][3]<<" us";if(i!=3)std::cout<<"; arena slots="<<last[i].slots<<"; live="<<last[i].live<<"; slot storage="<<last[i].slots*sizeof(Node)<<" bytes";std::cout<<'\n';}
}
// Text input: rule <pattern> => <replacement>, run <ground term>.
struct Parser {
    Arena& a; const std::string& line; size_t pos=0;
    std::unordered_map<std::string,int> variables;
    Parser(Arena& arena,const std::string& input):a(arena),line(input){}
    void ws(){while(pos<line.size()&&std::isspace(static_cast<unsigned char>(line[pos])))++pos;}
    bool eat(const std::string& token){ws();if(line.compare(pos,token.size(),token)==0){pos+=token.size();return true;}return false;}
    std::string name(){ws();size_t start=pos;while(pos<line.size()&&(std::isalnum(static_cast<unsigned char>(line[pos]))||line[pos]=='_'||line[pos]=='.'))++pos;if(start==pos)throw std::runtime_error("expected symbol");return line.substr(start,pos-start);}
    Expr expr(unsigned depth=0){if(depth>64)throw std::runtime_error("expression too deep");if(eat("$")){auto n=name();auto r=variables.emplace(n,static_cast<int>(variables.size()));return v(r.first->second);}
        Expr x{-1,a.symbol(name()),{}};if(eat("(")){if(!eat(")")){do{if(x.args.size()>=4)throw std::runtime_error("arity exceeds four");x.args.push_back(expr(depth+1));}while(eat(","));if(!eat(")"))throw std::runtime_error("expected )");}}return x;}
    void end(){ws();if(pos<line.size()&&line[pos]!='#')throw std::runtime_error("unexpected trailing input");}
    Id ground(const Expr& x){if(x.var>=0)throw std::runtime_error("run requires ground term");std::vector<Id> child;for(const auto& c:x.args)child.push_back(ground(c));return a.make(x.tag,child);}
};
void run_file(const std::string& path,Backend backend=Backend::Compiled){
    std::ifstream in(path);if(!in)throw std::runtime_error("cannot open "+path);
    Arena a;Engine e(a,backend);Slots slots{e,{}};std::string line;size_t n=0;
    while(std::getline(in,line)){++n;Parser p(a,line);p.ws();if(p.pos==line.size()||line[p.pos]=='#')continue;
        try{auto command=p.name();if(command=="rule"){auto lhs=p.expr();if(!p.eat("=>"))throw std::runtime_error("expected =>");auto rhs=p.expr();p.end();e.add(std::move(lhs),std::move(rhs));}
        else if(command=="run"||command=="step"){auto expr=p.expr();p.end();auto root=p.ground(expr);auto result=command=="run"?e.normalize(root):e.step(root).value_or(root);std::cout<<a.show(result)<<'\n';}
        else if(command=="slot"){auto name=p.name();if(!p.eat("="))throw std::runtime_error("expected =");auto expression=p.expr();p.end();slots.set(name,p.ground(expression));}
        else if(command=="apply"||command=="reduce"||command=="show"){auto name=p.name();p.end();if(command=="apply")slots.apply(name);else if(command=="reduce")slots.reduce(name);std::cout<<a.show(slots.get(name))<<'\n';}
        else if(command=="exchange"){auto first=p.name(),second=p.name();p.end();std::cout<<(slots.exchange(first,second)?"committed":"no match")<<'\n';}
        else if(command=="collect"){p.end();std::cout<<"reclaimed "<<slots.collect()<<" nodes; live "<<a.live()<<'\n';}
        else throw std::runtime_error("expected rule, run, step, slot, apply, reduce, show, exchange or collect");}
        catch(const std::exception& error){throw std::runtime_error(path+":"+std::to_string(n)+": "+error.what());}
    }
}
int main(int argc,char** argv){try{
    if(argc==3&&(std::string(argv[1])=="--run"||std::string(argv[1])=="--interpret")){run_file(argv[2],std::string(argv[1])=="--run"?Backend::Compiled:Backend::Interpreted);return 0;}
    if(argc>2)throw std::runtime_error("usage: exa [benchmark_count|--test|--run file|--interpret file]");
    demos();differential_tests();if(argc==2&&std::string(argv[1])=="--test")return 0;
    size_t n=argc==2?std::stoull(argv[1]):1000000;if(n<1||n>20000000)throw std::runtime_error("benchmark count must be 1..20000000");benchmark(n);stack_benchmark(std::min<size_t>(n,100000));
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
