#pragma once
// A guarded trace composes only statically proven root rewrites. The first
// rule remains a real guard; each subsequent unique root rule is matched
// symbolically against the preceding RHS. No observed value is assumed.
struct TracePlan {
    CompiledRule code;
    size_t steps=0,first_rule=0;
    std::unique_ptr<NativeProgram> native;
};
inline size_t expr_size(const Expr& e){size_t n=1;for(auto& c:e.args)n+=expr_size(c);return n;}
inline bool substitute_trace(const Expr& pattern,const Expr& value,std::array<const Expr*,16>& bindings){
    if(pattern.var>=0){
        if(bindings[pattern.var])return false; // do not remove nonlinear equality checks
        bindings[pattern.var]=&value;return true;
    }
    if(value.var>=0||pattern.tag!=value.tag||pattern.args.size()!=value.args.size())return false;
    for(size_t i=0;i<pattern.args.size();++i)if(!substitute_trace(pattern.args[i],value.args[i],bindings))return false;
    return true;
}
inline Expr trace_replace(const Expr& expr,const std::array<const Expr*,16>& bindings,size_t& budget){
    if(!budget--)throw std::runtime_error("trace expression budget");
    if(expr.var>=0){auto* value=bindings[expr.var];if(!value)throw std::runtime_error("trace unbound variable");size_t n=expr_size(*value);if(n>budget)throw std::runtime_error("trace expression budget");budget-=n;return *value;}
    Expr out{expr.var,expr.tag,{}};for(auto& c:expr.args)out.args.push_back(trace_replace(c,bindings,budget));return out;
}

// A mismatch is proven only by incompatible concrete constructors. Unknown
// captures cannot be assumed different. This preserves source-order priority.
inline bool trace_disjoint(const Expr& a,const Expr& b){
    if(a.var>=0||b.var>=0)return false;
    if(a.tag!=b.tag||a.args.size()!=b.args.size())return true;
    for(size_t i=0;i<a.args.size();++i)if(trace_disjoint(a.args[i],b.args[i]))return true;
    return false;
}
