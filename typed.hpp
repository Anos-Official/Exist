#pragma once
// Typed scalar primitives are ordinary explicit structural terms. User rules
// take priority; the primitive is only attempted when no rule matches.
inline std::optional<Id> typed_intrinsic(Arena& a,Id root){
    Node n=a.nodes[root];if(n.arity!=3||a.labels[n.tag]!="Compute")return {};
    auto name=[&](Id id){const auto& x=a.nodes.at(id);if(x.arity)throw std::runtime_error("expected scalar atom");return a.labels[x.tag];};
    auto op=name(n.args[0]);Node x=a.nodes[n.args[1]],y=a.nodes[n.args[2]];
    if(x.arity==0&&y.arity==0&&a.scalar_bits.count(x.tag)&&a.scalar_bits.count(y.tag)){
        auto lhs=a.labels[x.tag].substr(0,a.labels[x.tag].find('.')),rhs=a.labels[y.tag].substr(0,a.labels[y.tag].find('.'));
        if(lhs!=rhs)throw std::runtime_error("unboxed type mismatch");
        uint64_t l=uint64_t(x.args[0])|(uint64_t(x.args[1])<<32),r=uint64_t(y.args[0])|(uint64_t(y.args[1])<<32);
        auto boolean=[&](bool v){return a.atom(v?"B1.true":"B1.false");};
        if(lhs=="I64"){
            int64_t i,j;std::memcpy(&i,&l,8);std::memcpy(&j,&r,8);
            if(op=="eq")return boolean(i==j);
            if(op=="lt")return boolean(i<j);
            return a.atom("I64."+std::to_string(DataBank::arithmetic(i,j,op)));
        }
        if(lhs=="F64"){
            double i,j;std::memcpy(&i,&l,8);std::memcpy(&j,&r,8);
            if(op=="eq")return boolean(i==j);
            if(op=="lt")return boolean(i<j);
            double out=0;
            if(op=="add")out=i+j;else if(op=="sub")out=i-j;else if(op=="mul")out=i*j;else if(op=="div")out=i/j;else throw std::runtime_error("unknown float operation");
            if(!std::isfinite(out))throw std::runtime_error("nonfinite result");
            std::ostringstream label;label<<"F64."<<std::setprecision(std::numeric_limits<double>::max_digits10)<<out;return a.atom(label.str());
        }
        if(op=="eq")return boolean(l==r);
        if(op=="and")return boolean(l&&r);
        if(op=="or")return boolean(l||r);
        if(op=="xor")return boolean(bool(l)!=bool(r));
        throw std::runtime_error("unknown boolean operation");
    }
    auto scalar=[&](const Node& v){const auto& t=a.labels[v.tag];return t=="Int"||t=="Float"||t=="Bool";};
    if(!scalar(x)||!scalar(y))return {};
    if(x.arity!=1||y.arity!=1||x.tag!=y.tag)throw std::runtime_error("typed operand mismatch");
    auto type=a.labels[x.tag],lhs=name(x.args[0]),rhs=name(y.args[0]);
    auto result=[&](const std::string& t,const std::string& value){return a.term(t,{a.atom(value)});};
    auto boolean=[&](bool b){return result("Bool",b?"true":"false");};
    if(type=="Int"){
        auto l=Searches::integer(lhs),r=Searches::integer(rhs);
        if(op=="eq")return boolean(l==r);
        if(op=="lt")return boolean(l<r);
        return result(type,std::to_string(DataBank::arithmetic(l,r,op)));
    }
    if(type=="Float"){
        size_t lu=0,ru=0;auto l=std::stod(lhs,&lu),r=std::stod(rhs,&ru);
        if(lu!=lhs.size()||ru!=rhs.size()||!std::isfinite(l)||!std::isfinite(r))throw std::runtime_error("invalid floating operand");
        if(op=="eq")return boolean(l==r);
        if(op=="lt")return boolean(l<r);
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
        if(op=="eq")return boolean(l==r);
        throw std::runtime_error("unknown boolean operation");
    }
    throw std::runtime_error("unknown scalar type");
}
