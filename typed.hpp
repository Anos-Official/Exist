#pragma once
// Typed scalar primitives are ordinary explicit structural terms. User rules
// take priority; the primitive is only attempted when no rule matches.
inline std::optional<bool> gate_truth(const Arena& a,Id id){
    const auto& n=a.nodes.at(id);const auto& t=a.labels[n.tag];
    if(!n.arity&&t=="B1.true")return true;
    if(!n.arity&&t=="B1.false")return false;
    if(n.arity==1&&t=="Bool"){
        const auto& child=a.nodes[n.args[0]];const auto& label=a.labels[child.tag];
        if(!child.arity&&label=="true")return true;
        if(!child.arity&&label=="false")return false;
    }
    return {};
}
inline std::optional<Id> typed_intrinsic(Arena& a,Id root){
    Node n=a.nodes[root];if(n.arity!=3)return {};
    const auto& tag=a.labels[n.tag];
    if(tag=="Gate"){if(auto condition=gate_truth(a,n.args[0]))return n.args[*condition?1:2];return {};}
    if(tag!="Compute")return {};
    auto name=[&](Id id){const auto& x=a.nodes.at(id);if(x.arity)throw std::runtime_error("expected scalar atom");return a.labels[x.tag];};
    if(a.nodes[n.args[0]].arity)return {};
    std::string_view op=a.labels[a.nodes[n.args[0]].tag];Node x=a.nodes[n.args[1]],y=a.nodes[n.args[2]];
    auto compare=[&](auto l,auto r)->std::optional<bool>{
        if(op=="eq")return l==r;
        if(op=="ne")return l!=r;
        if(op=="lt")return l<r;
        if(op=="le")return l<=r;
        if(op=="gt")return l>r;
        if(op=="ge")return l>=r;
        return {};
    };
    if(x.arity==0&&y.arity==0&&a.scalar_flags[x.tag]&&a.scalar_flags[y.tag]){
        std::string_view lhs=a.labels[x.tag],rhs=a.labels[y.tag];lhs=lhs.substr(0,lhs.find('.'));rhs=rhs.substr(0,rhs.find('.'));
        if(lhs!=rhs)throw std::runtime_error("unboxed type mismatch");
        uint64_t l=uint64_t(x.args[0])|(uint64_t(x.args[1])<<32),r=uint64_t(y.args[0])|(uint64_t(y.args[1])<<32);
        auto boolean=[&](bool v){return a.atom(v?"B1.true":"B1.false");};
        if(lhs=="I64"){
            int64_t i,j;std::memcpy(&i,&l,8);std::memcpy(&j,&r,8);
            if(auto result=compare(i,j))return boolean(*result);
            return a.atom("I64."+std::to_string(DataBank::arithmetic(i,j,op)));
        }
        if(lhs=="F64"){
            double i,j;std::memcpy(&i,&l,8);std::memcpy(&j,&r,8);
            if(auto result=compare(i,j))return boolean(*result);
            double out=0;
            if(op=="add")out=i+j;else if(op=="sub")out=i-j;else if(op=="mul")out=i*j;else if(op=="div")out=i/j;else throw std::runtime_error("unknown float operation");
            if(!std::isfinite(out))throw std::runtime_error("nonfinite result");
            std::ostringstream label;label<<"F64."<<std::setprecision(std::numeric_limits<double>::max_digits10)<<out;return a.atom(label.str());
        }
        if(op=="eq"||op=="ne")return boolean(op=="eq"?l==r:l!=r);
        if(op=="and")return boolean(l&&r);
        if(op=="or")return boolean(l||r);
        if(op=="xor")return boolean(bool(l)!=bool(r));
        throw std::runtime_error("unknown boolean operation");
    }
    auto scalar=[&](const Node& v){const auto& t=a.labels[v.tag];return t=="Int"||t=="Float"||t=="Bool";};
    if((scalar(x)&&a.scalar_flags[y.tag])||(scalar(y)&&a.scalar_flags[x.tag]))throw std::runtime_error("typed operand mismatch");
    if(!scalar(x)||!scalar(y))return {};
    if(x.arity!=1||y.arity!=1||x.tag!=y.tag)throw std::runtime_error("typed operand mismatch");
    if(a.nodes[x.args[0]].arity||a.nodes[y.args[0]].arity)return {};
    auto type=a.labels[x.tag],lhs=name(x.args[0]),rhs=name(y.args[0]);
    auto result=[&](const std::string& t,const std::string& value){return a.term(t,{a.atom(value)});};
    auto boolean=[&](bool b){return result("Bool",b?"true":"false");};
    if(type=="Int"){
        auto l=Searches::integer(lhs),r=Searches::integer(rhs);
        if(auto result=compare(l,r))return boolean(*result);
        return result(type,std::to_string(DataBank::arithmetic(l,r,op)));
    }
    if(type=="Float"){
        size_t lu=0,ru=0;auto l=std::stod(lhs,&lu),r=std::stod(rhs,&ru);
        if(lu!=lhs.size()||ru!=rhs.size()||!std::isfinite(l)||!std::isfinite(r))throw std::runtime_error("invalid floating operand");
        if(auto result=compare(l,r))return boolean(*result);
        double v=0;
        if(op=="add")v=l+r;else if(op=="sub")v=l-r;else if(op=="mul")v=l*r;else if(op=="div")v=l/r;else throw std::runtime_error("unknown float operation");
        if(!std::isfinite(v))throw std::runtime_error("nonfinite result");
        std::ostringstream out;out<<std::setprecision(std::numeric_limits<double>::max_digits10)<<v;return result(type,out.str());
    }
    if(type=="Bool"){
        if((lhs!="true"&&lhs!="false")||(rhs!="true"&&rhs!="false"))throw std::runtime_error("invalid bool");
        bool l=lhs=="true",r=rhs=="true";
        if(op=="and")return boolean(l&&r);
        if(op=="or")return boolean(l||r);
        if(op=="xor")return boolean(l!=r);
        if(op=="eq"||op=="ne")return boolean(op=="eq"?l==r:l!=r);
        throw std::runtime_error("unknown boolean operation");
    }
    throw std::runtime_error("unknown scalar type");
}
