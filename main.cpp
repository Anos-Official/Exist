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
    std::unordered_map<std::string,Sym> names;
    std::vector<std::string> labels;
    std::unordered_map<Sym,Id> atoms;
    Sym symbol(const std::string& name) {
        if(auto i=names.find(name);i!=names.end()) return i->second;
        if(labels.size()>=NONE) throw std::runtime_error("symbol limit");
        Sym s=static_cast<Sym>(labels.size()); labels.push_back(name); names.emplace(name,s); return s;
    }
    Id make(Sym s, const std::vector<Id>& args={}) {
        if(args.size()>4 || s>=labels.size()) throw std::runtime_error("invalid node");
        for(auto a:args) if(a>=nodes.size()) throw std::runtime_error("invalid child");
        if(args.empty()) if(auto i=atoms.find(s);i!=atoms.end()) return i->second;
        if(nodes.size()>=1000000) throw std::runtime_error("arena node budget exhausted");
        Node n{s,static_cast<uint8_t>(args.size()),{}};
        std::copy(args.begin(),args.end(),n.args.begin());
        Id id=static_cast<Id>(nodes.size()); nodes.push_back(n);
        if(args.empty()) atoms.emplace(s,id);
        return id;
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
struct Engine {
    Arena& a; std::vector<Rule> rules;
    using Bindings=std::array<Id,16>;
    void add(Expr before,Expr after){
        unsigned bound=0; auto inspect=[&](auto&& self,const Expr& e,bool lhs)->void {
            if(e.var>=0){if(e.var>=16||!e.args.empty())throw std::runtime_error("invalid variable");unsigned bit=1u<<e.var;if(lhs)bound|=bit;else if(!(bound&bit))throw std::runtime_error("unbound RHS variable");}
            else{if(e.tag>=a.labels.size()||e.args.size()>4)throw std::runtime_error("invalid expression");for(auto& c:e.args)self(self,c,lhs);}
        };inspect(inspect,before,true);inspect(inspect,after,false);rules.push_back({std::move(before),std::move(after)});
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
    std::optional<Id> rewrite(Id root){
        for(const Rule& rule:rules){Bindings b;b.fill(NONE);if(match(rule.before,root,b))return build(rule.after,b);}return {};
    }
    // Deterministic leftmost-outermost reduction over the immutable tree.
    std::optional<Id> step(Id root,unsigned depth=0){
        if(depth>512)throw std::runtime_error("traversal depth budget exhausted");
        if(auto next=rewrite(root))return next;
        Node n=a.nodes.at(root); // copy: the arena can reallocate during recursion
        for(int i=0;i<n.arity;++i)if(auto next=step(n.args[i],depth+1)){
            std::vector<Id> children(n.args.begin(),n.args.begin()+n.arity);children[i]=*next;return a.make(n.tag,children);
        }return {};
    }
    Id normalize(Id root,size_t limit=1000){for(size_t i=0;i<limit;++i){auto next=step(root);if(!next)return root;root=*next;}throw std::runtime_error("rewrite budget exhausted");}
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
    Arena a;Engine e{a,{}};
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
    Engine tm{a,{}};transition(tm,"Carry","1","Carry","0",'L');transition(tm,"Carry","0","Halt","1",'S');transition(tm,"Carry","Blank","Halt","1",'S');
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
    Engine loop{a,{}};loop.add(p(a,"Again"),p(a,"Again"));bool budget=false;try{loop.normalize(a.atom("Again"),4);}catch(const std::runtime_error&){budget=true;}check(budget,"nonterminating rule stopped by budget");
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
void benchmark(size_t count){
    Arena a;Engine e{a,{}};Id zero=a.atom("0"),one=a.atom("1");std::array<Id,8> roots{};
    const auto reference=[](unsigned key)->uint8_t{return (key&3u)!=0&&key!=7;};
    for(unsigned i=0;i<8;++i){auto bit=[&](unsigned shift){return ((i>>shift)&1)?one:zero;};auto pat=[&](unsigned shift){return p(a,((i>>shift)&1)?"1":"0");};roots[i]=a.term("Rule110",{bit(2),bit(1),bit(0)});e.add(p(a,"Rule110",{pat(2),pat(1),pat(0)}),p(a,reference(i)?"1":"0"));}
    auto t=std::chrono::steady_clock::now();auto kernel=BinaryKernel::compile(e,roots,zero,one);auto compile_us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-t).count();
    bool valid=true;for(unsigned i=0;i<8;++i)valid&=kernel.eval(i)==reference(i);check(valid&&kernel.truth==110,"compiled kernel agrees for all 8 inputs");
    std::vector<uint8_t> data(count);uint32_t rng=0x9e3779b9u;uint64_t expected=0;
    for(auto& key:data){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;key=rng&7;expected+=reference(key);}
    auto generic=[&](){uint64_t s=0;for(auto key:data){auto r=e.rewrite(roots[key]);if(!r)throw std::runtime_error("no rule");s+=(*r==one);}return s;};
    auto compiled=[&](){uint64_t s=0;for(auto key:data)s+=kernel.eval(key);return s;};
    auto native=[&](){uint64_t s=0;for(auto key:data)s+=reference(key);return s;};
    auto native_lut=[&](){uint64_t s=0;for(auto key:data)s+=(110u>>key)&1u;return s;};
    // One warmup for each backend, then seven measured runs.
    time_ms(generic,expected);time_ms(compiled,expected);time_ms(native,expected);time_ms(native_lut,expected);
    std::array<std::vector<double>,4> samples;
    for(int i=0;i<7;++i){ // alternate order to reduce systematic warm-order bias
        if(i%2==0){samples[0].push_back(time_ms(generic,expected));samples[1].push_back(time_ms(compiled,expected));samples[2].push_back(time_ms(native,expected));samples[3].push_back(time_ms(native_lut,expected));}
        else{samples[3].push_back(time_ms(native_lut,expected));samples[2].push_back(time_ms(native,expected));samples[1].push_back(time_ms(compiled,expected));samples[0].push_back(time_ms(generic,expected));}
    }
    std::cout<<"\nBenchmark: "<<count<<" independent Rule 110 cell transitions, 7 runs, ms\n"<<"Input and root construction excluded; specialization setup: "<<compile_us<<" us\n"<<"Checksum: "<<expected<<"; node size: "<<sizeof(Node)<<" bytes; arena nodes: "<<a.nodes.size()<<'\n';
    const char* labels[]={"EXA interpreted","EXA specialized","Native C++ logic","Native C++ LUT"};
    std::cout<<std::fixed<<std::setprecision(3);
    for(int i=0;i<4;++i){auto& v=samples[i];std::sort(v.begin(),v.end());std::cout<<std::setw(19)<<labels[i]<<" median="<<v[3]<<" min="<<v.front()<<" max="<<v.back()<<'\n';}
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
void run_file(const std::string& path){
    std::ifstream in(path);if(!in)throw std::runtime_error("cannot open "+path);
    Arena a;Engine e{a,{}};std::string line;size_t n=0;
    while(std::getline(in,line)){++n;Parser p(a,line);p.ws();if(p.pos==line.size()||line[p.pos]=='#')continue;
        try{auto command=p.name();if(command=="rule"){auto lhs=p.expr();if(!p.eat("=>"))throw std::runtime_error("expected =>");auto rhs=p.expr();p.end();e.add(std::move(lhs),std::move(rhs));}
        else if(command=="run"||command=="step"){auto expr=p.expr();p.end();auto root=p.ground(expr);auto result=command=="run"?e.normalize(root):e.step(root).value_or(root);std::cout<<a.show(result)<<'\n';}
        else throw std::runtime_error("expected rule, run or step");}
        catch(const std::exception& error){throw std::runtime_error(path+":"+std::to_string(n)+": "+error.what());}
    }
}
int main(int argc,char** argv){try{
    if(argc==3&&std::string(argv[1])=="--run"){run_file(argv[2]);return 0;}
    if(argc>2)throw std::runtime_error("usage: exa [benchmark_count|--test|--run file]");
    demos();if(argc==2&&std::string(argv[1])=="--test")return 0;
    size_t n=argc==2?std::stoull(argv[1]):1000000;if(n<1||n>20000000)throw std::runtime_error("benchmark count must be 1..20000000");benchmark(n);
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
