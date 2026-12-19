#pragma once
// Offline compilation emits direct, statically specialized matcher/builders.
// The generated C++ executable does not include EXA or load/compile rules.
class Targets {
    using Bytes=DataBank::Buffer;
    static std::string literal(const std::string& text){
        std::ostringstream out;out<<'"';
        for(unsigned char c:text){out<<'\\'<<std::oct<<std::setw(3)<<std::setfill('0')<<unsigned(c);}
        out<<'"';return out.str();
    }
    static void uleb(Bytes& b,uint32_t n){do{uint8_t c=n&127;n>>=7;b.push_back(c|(n?128:0));}while(n);}
    static void sleb(Bytes& b,int32_t n){for(;;){uint8_t c=n&127;n>>=7;bool end=(n==0&&!(c&64))||(n==-1&&(c&64));b.push_back(c|(end?0:128));if(end)break;}}
    static void name(Bytes& b,const std::string& n){uleb(b,static_cast<uint32_t>(n.size()));b.insert(b.end(),n.begin(),n.end());}
    static void section(Bytes& out,uint8_t id,const Bytes& b){out.push_back(id);uleb(out,static_cast<uint32_t>(b.size()));out.insert(out.end(),b.begin(),b.end());}
    static void local(Bytes& b,uint8_t op,uint32_t r){b.push_back(op);uleb(b,r);}
    static void constant(Bytes& b,int32_t n){b.push_back(0x41);sleb(b,n);}
    static void call(Bytes& b,uint32_t f){b.push_back(0x10);uleb(b,f);}
    static void reject(Bytes& b){b.insert(b.end(),{0x45,0x04,0x40});constant(b,-1);b.insert(b.end(),{0x0f,0x0b});}
public:
    static Bytes cpp(const Engine& e){
        std::ostringstream o;
        o<<R"EXA(#include <array>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>
#include <stdexcept>
#include <cctype>
#include <cstdlib>
#include <cmath>
#include <limits>
#include <sstream>
#include <iomanip>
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
bool packed_tag(const std::string& tag){return tag.rfind("I64.",0)==0||tag.rfind("F64.",0)==0||tag.rfind("B1.",0)==0;}
std::string canonical(std::string tag){
 if(tag.rfind("I64.",0)==0){auto t=tag.substr(4);size_t used=0;auto n=std::stoll(t,&used);if(used!=t.size())throw std::runtime_error("integer literal");return "I64."+std::to_string(n);}
 if(tag.rfind("F64.",0)==0){auto n=parse_float(tag.substr(4));if(n==0)n=0;std::ostringstream out;out<<"F64."<<std::setprecision(std::numeric_limits<double>::max_digits10)<<n;return out.str();}
 if(tag.rfind("B1.",0)==0&&tag!="B1.true"&&tag!="B1.false")throw std::runtime_error("boolean literal");
 return tag;
}
using Id=uint32_t; constexpr Id NONE=UINT32_MAX;
struct N{std::string tag;std::vector<Id> c;};
std::vector<N> nodes;
Id make(std::string tag,std::initializer_list<Id> args){if(nodes.size()>=1000000)throw std::runtime_error("node budget");if(packed_tag(tag)&&args.size())throw std::runtime_error("packed scalar children");nodes.push_back({canonical(tag),args});return Id(nodes.size()-1);}
bool test(Id id,const std::string& tag,size_t n){return nodes.at(id).tag==tag&&nodes.at(id).c.size()==n;}
bool eq(Id a,Id b,unsigned d=0){if(d>512)throw std::runtime_error("depth");if(a==b)return true;auto& x=nodes[a];auto& y=nodes[b];if(x.tag!=y.tag||x.c.size()!=y.c.size())return false;for(size_t i=0;i<x.c.size();++i)if(!eq(x.c[i],y.c[i],d+1))return false;return true;}
)EXA";
        if(e.intrinsics)o<<R"EXA(
int truth(Id id){auto& n=nodes[id];if(n.c.empty()){if(n.tag=="B1.true")return 1;if(n.tag=="B1.false")return 0;}if(n.tag=="Bool"&&n.c.size()==1&&nodes[n.c[0]].c.empty()){auto& t=nodes[n.c[0]].tag;if(t=="true")return 1;if(t=="false")return 0;}return -1;}
Id compute(Id root){
 auto n=nodes[root];if(n.c.size()!=3)return NONE;
 if(n.tag=="Gate"){int b=truth(n.c[0]);return b<0?NONE:n.c[b?1:2];}
 if(n.tag!="Compute"||!nodes[n.c[0]].c.empty())return NONE;
 auto op=nodes[n.c[0]].tag;auto x=nodes[n.c[1]],y=nodes[n.c[2]];
 auto scalar=[](const N& t){return t.tag=="Int"||t.tag=="Float"||t.tag=="Bool"||t.tag.rfind("I64.",0)==0||t.tag.rfind("F64.",0)==0||t.tag.rfind("B1.",0)==0;};
 if(!scalar(x)||!scalar(y))return NONE;
 bool packed=x.tag.find('.')!=std::string::npos;
 std::string type=packed?x.tag.substr(0,x.tag.find('.')):x.tag,other=packed?y.tag.substr(0,y.tag.find('.')):y.tag;
 if(type!=other||(!packed&&(x.c.size()!=1||y.c.size()!=1)))throw std::runtime_error("typed operand mismatch");
 if(!packed&&(!nodes[x.c[0]].c.empty()||!nodes[y.c[0]].c.empty()))return NONE;
 auto a=packed?x.tag.substr(x.tag.find('.')+1):nodes[x.c[0]].tag,b=packed?y.tag.substr(y.tag.find('.')+1):nodes[y.c[0]].tag;
 auto value=[&](std::string t,std::string v){return packed?make(t+"."+v,{}):make(t,{make(v,{})});};
 auto boolean=[&](bool v){return value(packed?"B1":"Bool",v?"true":"false");};
 if(type=="I64"||type=="Int"){
  size_t u=0,v=0;int64_t i=std::stoll(a,&u),j=std::stoll(b,&v);if(u!=a.size()||v!=b.size())throw std::runtime_error("integer literal");
  if(op=="eq")return boolean(i==j);if(op=="ne")return boolean(i!=j);if(op=="lt")return boolean(i<j);if(op=="le")return boolean(i<=j);if(op=="gt")return boolean(i>j);if(op=="ge")return boolean(i>=j);
  using L=std::numeric_limits<int64_t>;int64_t z=0;
  if(op=="add"){if((j>0&&i>L::max()-j)||(j<0&&i<L::min()-j))throw std::runtime_error("overflow");z=i+j;}
  else if(op=="sub"){if((j<0&&i>L::max()+j)||(j>0&&i<L::min()+j))throw std::runtime_error("overflow");z=i-j;}
  else if(op=="mul"){if(i>0?(j>0?i>L::max()/j:j<L::min()/i):i<0?(j>0?i<L::min()/j:j<0&&i<L::max()/j):false)throw std::runtime_error("overflow");z=i*j;}
  else if(op=="div"){if(!j||(i==L::min()&&j==-1))throw std::runtime_error("division");z=i/j;}else throw std::runtime_error("operation");
  return value(type,std::to_string(z));
 }
 if(type=="F64"||type=="Float"){
  double i=parse_float(a),j=parse_float(b);
  if(op=="eq")return boolean(i==j);if(op=="ne")return boolean(i!=j);if(op=="lt")return boolean(i<j);if(op=="le")return boolean(i<=j);if(op=="gt")return boolean(i>j);if(op=="ge")return boolean(i>=j);
  double z;if(op=="add")z=i+j;else if(op=="sub")z=i-j;else if(op=="mul")z=i*j;else if(op=="div")z=i/j;else throw std::runtime_error("operation");
  if(!std::isfinite(z))throw std::runtime_error("nonfinite");std::ostringstream o;o<<std::setprecision(std::numeric_limits<double>::max_digits10)<<z;return value(type,o.str());
 }
 if((a!="true"&&a!="false")||(b!="true"&&b!="false"))throw std::runtime_error("boolean literal");
 bool i=a=="true",j=b=="true";
 if(op=="eq")return boolean(i==j);if(op=="ne")return boolean(i!=j);if(op=="and")return boolean(i&&j);if(op=="or")return boolean(i||j);if(op=="xor")return boolean(i!=j);
 throw std::runtime_error("operation");
}
)EXA";
        for(size_t i=0;i<e.code.size();++i){
            auto& c=e.code[i];o<<"Id r"<<i<<"(Id root){std::array<Id,"<<c.next_reg<<"> r{};r[0]=root;\n";
            for(auto& t:c.tests){
                if(t.op==MatchOp::Equal)o<<"if(!eq(r["<<t.src<<"],r["<<t.other<<"]))return NONE;\n";
                else{
                    o<<"if(!test(r["<<t.src<<"],"<<literal(e.a.labels[t.tag])<<","<<unsigned(t.arity)<<"))return NONE;\n";
                    for(size_t j=0;j<t.arity;++j)o<<"r["<<t.other+j<<"]=nodes[r["<<t.src<<"]].c["<<j<<"];\n";
                }
            }
            for(auto& b:c.builds){
                o<<"r["<<b.dest<<"]=make("<<literal(e.a.labels[b.tag])<<",{";
                for(size_t j=0;j<b.arity;++j){if(j)o<<",";o<<"r["<<b.args[j]<<"]";}
                o<<"});\n";
            }
            o<<"return r["<<c.result<<"]; }\n";
        }
        o<<"Id rewrite(Id root){Id n=NONE;(void)root;";
        for(size_t i=0;i<e.code.size();++i)o<<"if((n=r"<<i<<"(root))!=NONE)return n;";
        o<<(e.intrinsics?"return compute(root);}\n":"return n;}\n");
        o<<"constexpr bool typed_enabled="<<(e.intrinsics?"true":"false")<<";\n";
        o<<R"EXA(Id step(Id root,unsigned depth=0){if(depth>512)throw std::runtime_error("depth");Id n=rewrite(root);if(n!=NONE)return n;N copy=nodes[root];bool gate=typed_enabled&&copy.tag=="Gate"&&copy.c.size()==3;for(size_t i=0;i<(gate?1:copy.c.size());++i){n=step(copy.c[i],depth+1);if(n!=NONE){copy.c[i]=n;if(nodes.size()>=1000000)throw std::runtime_error("node budget");nodes.push_back(copy);return Id(nodes.size()-1);}}if(gate)throw std::runtime_error("Gate condition did not resolve to a Boolean");return NONE;}
void ws(const std::string& s,size_t& i){while(i<s.size()&&std::isspace(static_cast<unsigned char>(s[i])))++i;}
Id parse(const std::string& s,size_t& i,size_t d=0){if(d>64)throw std::runtime_error("depth");ws(s,i);size_t start=i;while(i<s.size()&&(std::isalnum(static_cast<unsigned char>(s[i]))||s[i]=='_'||s[i]=='.'||s[i]=='-'||s[i]=='+'))++i;if(start==i)throw std::runtime_error("expected tag");N n{canonical(s.substr(start,i-start)),{}};ws(s,i);if(i<s.size()&&s[i]=='('){++i;ws(s,i);if(i<s.size()&&s[i]!=')')for(;;){if(n.c.size()==4)throw std::runtime_error("arity");n.c.push_back(parse(s,i,d+1));ws(s,i);if(i==s.size()||s[i]!=',')break;++i;}if(i==s.size()||s[i++]!=')')throw std::runtime_error("expected )");}if(nodes.size()>=1000000)throw std::runtime_error("node budget");if(packed_tag(n.tag)&&!n.c.empty())throw std::runtime_error("packed scalar children");nodes.push_back(n);return Id(nodes.size()-1);}
std::string show(Id id,unsigned d=0){if(d>512)throw std::runtime_error("depth");auto& n=nodes[id];std::string s=n.tag;if(!n.c.empty()){s+='(';for(size_t i=0;i<n.c.size();++i){if(i)s+=", ";s+=show(n.c[i],d+1);}s+=')';}return s;}
int main(int argc,char** argv){try{if(argc!=2)throw std::runtime_error("usage: program TERM");std::string s=argv[1];size_t i=0;Id root=parse(s,i);ws(s,i);if(i!=s.size())throw std::runtime_error("trailing input");for(size_t turns=0;turns<=1000;++turns){Id n=step(root);if(n==NONE){std::cout<<show(root)<<'\n';return 0;}if(turns==1000)break;root=n;}throw std::runtime_error("rewrite budget exhausted");}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
)EXA";
        auto text=o.str();return Bytes(text.begin(),text.end());
    }
    // A true wasm32 module: rules execute compiled register instructions,
    // calling the host's immutable-arena ABI. No EXA bytecode interpreter.
    static Bytes wasm(const Engine& e){
        if(e.code.size()>1000)throw std::runtime_error("wasm rule budget");
        Bytes out{0,97,115,109,1,0,0,0},b;
        uleb(b,5);for(unsigned n:{3u,2u,2u,6u,1u}){b.push_back(0x60);uleb(b,n);for(unsigned j=0;j<n;++j)b.push_back(0x7f);b.insert(b.end(),{1,0x7f});}section(out,1,b);
        b.clear();uleb(b,4);unsigned type=0;for(auto n:{"test","child","equal","build"}){name(b,"exa");name(b,n);b.push_back(0);uleb(b,type++);}section(out,2,b);
        b.clear();uleb(b,static_cast<uint32_t>(e.code.size()+1));for(size_t i=0;i<=e.code.size();++i)uleb(b,4);section(out,3,b);
        b.clear();uleb(b,1);name(b,"rewrite");b.push_back(0);uleb(b,static_cast<uint32_t>(4+e.code.size()));section(out,7,b);
        b.clear();uleb(b,static_cast<uint32_t>(e.code.size()+1));
        auto body=[&](Bytes& code){code.push_back(0x0b);uleb(b,static_cast<uint32_t>(code.size()));b.insert(b.end(),code.begin(),code.end());};
        for(auto& c:e.code){
            Bytes w;uleb(w,c.next_reg>1?1:0);if(c.next_reg>1){uleb(w,c.next_reg-1);w.push_back(0x7f);}
            for(auto& t:c.tests){
                local(w,0x20,t.src);
                if(t.op==MatchOp::Equal){local(w,0x20,t.other);call(w,2);reject(w);}
                else{
                    constant(w,static_cast<int32_t>(t.tag));constant(w,t.arity);call(w,0);reject(w);
                    for(size_t i=0;i<t.arity;++i){local(w,0x20,t.src);constant(w,static_cast<int32_t>(i));call(w,1);local(w,0x21,static_cast<uint32_t>(t.other+i));}
                }
            }
            for(auto& v:c.builds){
                constant(w,static_cast<int32_t>(v.tag));constant(w,v.arity);
                for(size_t i=0;i<4;++i)if(i<v.arity)local(w,0x20,v.args[i]);else constant(w,0);
                call(w,3);local(w,0x21,v.dest);
            }
            local(w,0x20,c.result);body(w);
        }
        Bytes w{1,1,0x7f};
        for(size_t i=0;i<e.code.size();++i){local(w,0x20,0);call(w,static_cast<uint32_t>(i+4));local(w,0x22,1);constant(w,-1);w.insert(w.end(),{0x47,0x04,0x40});local(w,0x20,1);w.insert(w.end(),{0x0f,0x0b});}
        constant(w,-1);body(w);section(out,10,b);
        b.clear();name(b,"exa.symbols");uleb(b,static_cast<uint32_t>(e.a.labels.size()));for(auto& n:e.a.labels)name(b,n);section(out,0,b);
        if(e.intrinsics){b.clear();name(b,"exa.typed");section(out,0,b);}
        if(out.size()>1000000)throw std::runtime_error("wasm image budget");
        return out;
    }
    static Bytes shader(const std::string& op){
        std::string symbol;if(op=="add")symbol="+";else if(op=="sub")symbol="-";else if(op=="mul")symbol="*";else if(op=="div")symbol="/";else throw std::runtime_error("unknown GPU field operation");
        std::string s="@group(0) @binding(0) var<storage,read> a:array<f32>;\n@group(0) @binding(1) var<storage,read> b:array<f32>;\n@group(0) @binding(2) var<storage,read_write> result:array<f32>;\n@compute @workgroup_size(64) fn main(@builtin(global_invocation_id) id:vec3<u32>){let i=id.x;if(i<arrayLength(&result)&&i<arrayLength(&a)&&i<arrayLength(&b)){result[i]=a[i] "+symbol+" b[i];}}\n";
        return Bytes(s.begin(),s.end());
    }
};
