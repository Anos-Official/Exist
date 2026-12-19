#pragma once
// Portable verified rule image. Stores symbolic rules and canonical register
// bytecode, independent of arena IDs or executable-memory addresses.
// Import validates all records in a temporary engine before installation.
class RuleImage {
    static void write_expr(std::ostream& out,const Arena& a,const Expr& e){
        if(e.var>=0){out<<"V "<<e.var<<' ';return;}
        out<<"T "<<std::quoted(a.labels[e.tag])<<' '<<e.args.size()<<' ';
        for(auto& c:e.args)write_expr(out,a,c);
    }
    static Expr read_expr(std::istream& in,Arena& a,size_t depth=0){
        if(depth>64)throw std::runtime_error("image expression depth");
        char type=0;if(!(in>>type))throw std::runtime_error("image truncated");
        if(type=='V'){int n;if(!(in>>n)||n<0||n>=16)throw std::runtime_error("image variable");return v(n);}
        if(type!='T')throw std::runtime_error("image expression opcode");
        std::string text;size_t count;
        if(!(in>>std::quoted(text)>>count)||text.empty()||text.size()>4096||count>4)throw std::runtime_error("image symbol");
        Expr expr{-1,a.symbol(text),{}};for(size_t i=0;i<count;++i)expr.args.push_back(read_expr(in,a,depth+1));return expr;
    }
    static std::string bytecode(const Engine& e,const CompiledRule& c){
        std::ostringstream out;out<<c.result<<' '<<c.next_reg<<' '<<c.tests.size()<<' '<<c.builds.size()<<' ';
        for(auto& t:c.tests){out<<unsigned(t.op==MatchOp::Equal)<<' '<<t.src<<' '<<t.other<<' '<<unsigned(t.arity)<<' ';if(t.op==MatchOp::Test)out<<std::quoted(e.a.labels[t.tag])<<' ';}
        for(auto& b:c.builds){out<<std::quoted(e.a.labels[b.tag])<<' '<<b.dest<<' '<<unsigned(b.arity)<<' ';for(size_t i=0;i<b.arity;++i)out<<b.args[i]<<' ';}
        return out.str();
    }
    static Expr translate(const Expr& in,const Arena& a,Arena& b){
        if(in.var>=0)return v(in.var);
        Expr out{-1,b.symbol(a.labels[in.tag]),{}};for(auto& child:in.args)out.args.push_back(translate(child,a,b));return out;
    }
public:
    static DataBank::Buffer save(const Engine& e){
        std::ostringstream out;out<<"EXA-IR-2 "<<e.rules.size()<<' '<<e.intrinsics<<'\n';
        for(size_t i=0;i<e.rules.size();++i){
            write_expr(out,e.a,e.rules[i].before);write_expr(out,e.a,e.rules[i].after);
            out<<std::quoted(bytecode(e,e.code[i]))<<'\n';
        }
        auto s=out.str();if(s.size()>1000000)throw std::runtime_error("rule image budget");
        return DataBank::Buffer(s.begin(),s.end());
    }
    static size_t load(Engine& e,const DataBank::Buffer& buffer,bool restore_mode=false){
        if(buffer.size()>1000000)throw std::runtime_error("rule image budget");
        std::istringstream in(std::string(buffer.begin(),buffer.end()));
        std::string magic;size_t count;
        if(!(in>>magic>>count)||(magic!="EXA-IR-1"&&magic!="EXA-IR-2")||count>10000)throw std::runtime_error("invalid rule image");
        bool typed=false;if(magic=="EXA-IR-2"){int mode;if(!(in>>mode)||(mode!=0&&mode!=1))throw std::runtime_error("invalid image intrinsic mode");typed=mode!=0;}
        Arena temp;Engine verify(temp,Backend::Compiled);
        for(size_t i=0;i<count;++i){
            auto lhs=read_expr(in,temp),rhs=read_expr(in,temp);std::string ir;
            if(!(in>>std::quoted(ir)))throw std::runtime_error("truncated rule image");
            verify.add(std::move(lhs),std::move(rhs));
            if(ir!=bytecode(verify,verify.code.back()))throw std::runtime_error("rule image verification failed");
        }
        in>>std::ws;if(!in.eof())throw std::runtime_error("trailing rule image data");
        for(auto& rule:verify.rules)e.add(translate(rule.before,temp,e.a),translate(rule.after,temp,e.a));
        if(restore_mode)e.intrinsics=typed;
        return count;
    }
};
