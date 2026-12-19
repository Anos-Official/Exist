#pragma once
#include "vectors.hpp"
// Contiguous typed data lives outside the symbolic arena. Immutable shared
// values permit cheap snapshots. Explicit bridge imports/exports scalar data.
class DataBank {
public:
    struct Field{size_t rows,cols;std::vector<int64_t> cells;};
    using Buffer=std::vector<uint8_t>;
    struct Value;
    using Ref=std::shared_ptr<const Value>;
    using Record=std::map<std::string,Ref>;
    struct Value{std::variant<int64_t,double,bool,std::string,Buffer,Field,Record,FloatField> data;};
private:
    std::map<std::string,Ref> values;
    static constexpr size_t MAX=1000000;
    size_t byte_limit=64*1024*1024;
    size_t bytes_with(const std::string& name,const Ref& replacement)const{
        std::set<const Value*> seen;size_t total=0;
        auto scan=[&](auto&& self,const Ref& v)->void{
            if(!seen.insert(v.get()).second)return;
            total+=sizeof(Value);
            std::visit([&](auto& x){using T=std::decay_t<decltype(x)>;
                if constexpr(std::is_same_v<T,std::string>||std::is_same_v<T,Buffer>)total+=x.size();
                else if constexpr(std::is_same_v<T,Field>||std::is_same_v<T,FloatField>)total+=x.cells.size()*8;
                else if constexpr(std::is_same_v<T,Record>)for(auto& entry:x){total+=entry.first.size()+sizeof(Ref);self(self,entry.second);}
            },v->data);
        };
        for(auto& entry:values)if(entry.first!=name)scan(scan,entry.second);
        if(replacement)scan(scan,replacement);
        return total;
    }
    void put_ref(const std::string& name,Ref value){
        if(bytes_with(name,value)>byte_limit)throw std::runtime_error("data byte budget");
        values[name]=std::move(value);
    }
public:
    template<class T> void set(const std::string& n,T value){put_ref(n,std::make_shared<const Value>(Value{std::move(value)}));}
    size_t bytes()const{return bytes_with("",{});}
    void limit(size_t n){if(n<bytes())throw std::runtime_error("data limit below live bytes");byte_limit=n;}
    Ref get(const std::string& n)const{return values.at(n);}
    template<class T> const T& as(const std::string& n)const{return std::get<T>(get(n)->data);}
    void copy(const std::string& src,const std::string& dst){
        // Source is already in this DataBank's deduplicated byte budget.
        // Aliasing it can never increase reachable unique payload bytes.
        auto ref=get(src);values.insert_or_assign(dst,std::move(ref));
    }
    void publish(const std::string& dest,Ref value){if(!value)throw std::runtime_error("empty data reference");put_ref(dest,std::move(value));}
    // Logical bytes for a shared immutable packet, including nested records.
    static size_t payload_bytes(const Ref& value){
        std::set<const Value*> seen;size_t bytes=0;
        auto visit=[&](auto&& self,const Ref& ref)->void{
            if(!seen.insert(ref.get()).second)return;
            bytes+=sizeof(Value);
            std::visit([&](const auto& x){using T=std::decay_t<decltype(x)>;
                if constexpr(std::is_same_v<T,std::string>||std::is_same_v<T,Buffer>)bytes+=x.size();
                else if constexpr(std::is_same_v<T,Field>||std::is_same_v<T,FloatField>)bytes+=x.cells.size()*8;
                else if constexpr(std::is_same_v<T,Record>)for(const auto& item:x){bytes+=item.first.size()+sizeof(Ref);self(self,item.second);}
            },ref->data);
        };
        if(!value)throw std::runtime_error("empty data reference");
        visit(visit,value);return bytes;
    }
    void drop(const std::string& n){if(!values.erase(n))throw std::runtime_error("unknown data");}
    enum class Arithmetic {Add,Sub,Mul,Div};
    static Arithmetic arithmetic_op(std::string_view op){
        if(op=="add")return Arithmetic::Add;
        if(op=="sub")return Arithmetic::Sub;
        if(op=="mul")return Arithmetic::Mul;
        if(op=="div")return Arithmetic::Div;
        throw std::runtime_error("unknown arithmetic operation");
    }
    static int64_t arithmetic(int64_t a,int64_t b,Arithmetic op){
        using L=std::numeric_limits<int64_t>;
        if(op==Arithmetic::Add){if((b>0&&a>L::max()-b)||(b<0&&a<L::min()-b))throw std::runtime_error("integer overflow");return a+b;}
        if(op==Arithmetic::Sub){if((b<0&&a>L::max()+b)||(b>0&&a<L::min()+b))throw std::runtime_error("integer overflow");return a-b;}
        if(op==Arithmetic::Mul){
            if(a>0?(b>0?a>L::max()/b:b<L::min()/a):a<0?(b>0?a<L::min()/b:b<0&&a<L::max()/b):false)throw std::runtime_error("integer overflow");
            return a*b;
        }
        if(op==Arithmetic::Div){if(!b||(a==L::min()&&b==-1))throw std::runtime_error("integer division error");return a/b;}
        throw std::runtime_error("unknown arithmetic operation");
    }
    static int64_t arithmetic(int64_t a,int64_t b,std::string_view op){return arithmetic(a,b,arithmetic_op(op));}
    void compute(const std::string& dest,const std::string& op,const std::string& x,const std::string& y){
        auto a=get(x),b=get(y);
        if(a->data.index()!=b->data.index())throw std::runtime_error("data type mismatch");
        auto comparison=[&](auto l,auto r)->std::optional<bool>{if(op=="eq")return l==r;if(op=="ne")return l!=r;if(op=="lt")return l<r;if(op=="le")return l<=r;if(op=="gt")return l>r;if(op=="ge")return l>=r;return {};};
        if(auto i=std::get_if<int64_t>(&a->data)){if(auto c=comparison(*i,std::get<int64_t>(b->data))){set(dest,*c);return;}}
        if(auto f=std::get_if<double>(&a->data)){if(auto c=comparison(*f,std::get<double>(b->data))){set(dest,*c);return;}}
        if(auto i=std::get_if<bool>(&a->data)){if(op=="eq"||op=="ne"){set(dest,op=="eq"?*i==std::get<bool>(b->data):*i!=std::get<bool>(b->data));return;}}
        if(auto t=std::get_if<std::string>(&a->data)){if(op=="eq"||op=="ne"){set(dest,op=="eq"?*t==std::get<std::string>(b->data):*t!=std::get<std::string>(b->data));return;}}
        if(auto i=std::get_if<int64_t>(&a->data)){set(dest,arithmetic(*i,std::get<int64_t>(b->data),op));return;}
        if(auto f=std::get_if<double>(&a->data)){
            double g=std::get<double>(b->data),r=0;
            if(op=="add")r=*f+g;else if(op=="sub")r=*f-g;else if(op=="mul")r=*f*g;else if(op=="div")r=*f/g;else throw std::runtime_error("unknown floating operation");
            if(!std::isfinite(r))throw std::runtime_error("nonfinite result");
            set(dest,r);return;
        }
        if(auto s=std::get_if<std::string>(&a->data)){if(op!="concat")throw std::runtime_error("unknown string operation");auto t=*s+std::get<std::string>(b->data);if(t.size()>MAX)throw std::runtime_error("string budget");set(dest,std::move(t));return;}
        if(auto i=std::get_if<bool>(&a->data)){auto j=std::get<bool>(b->data);if(op=="and")set(dest,*i&&j);else if(op=="or")set(dest,*i||j);else if(op=="xor")set(dest,*i!=j);else throw std::runtime_error("unknown boolean operation");return;}
        throw std::runtime_error("unsupported scalar operation");
    }
    void field(const std::string& name,size_t rows,size_t cols,std::vector<int64_t> cells){
        if(!rows||!cols||rows>MAX/cols||rows*cols!=cells.size())throw std::runtime_error("invalid field dimensions");
        set(name,Field{rows,cols,std::move(cells)});
    }
    void fill(const std::string& name,size_t rows,size_t cols,int64_t value){
        if(!rows||!cols||rows>MAX/cols)throw std::runtime_error("invalid field dimensions");
        field(name,rows,cols,std::vector<int64_t>(rows*cols,value));
    }
    void map(const std::string& src,const std::string& dest,const std::string& op,int64_t scalar,LanePool& lanes){
        auto& input=as<Field>(src);auto operation=arithmetic_op(op);Field out{input.rows,input.cols,std::vector<int64_t>(input.cells.size())};
        tiles(out.cells.size(),lanes,[&](size_t i){out.cells[i]=arithmetic(input.cells[i],scalar,operation);});
        set(dest,std::move(out));
    }
    void zip(const std::string& x,const std::string& y,const std::string& dest,const std::string& op,LanePool& lanes){
        auto& a=as<Field>(x);auto& b=as<Field>(y);if(a.rows!=b.rows||a.cols!=b.cols)throw std::runtime_error("field shape mismatch");
        auto operation=arithmetic_op(op);Field out{a.rows,a.cols,std::vector<int64_t>(a.cells.size())};tiles(out.cells.size(),lanes,[&](size_t i){out.cells[i]=arithmetic(a.cells[i],b.cells[i],operation);});set(dest,std::move(out));
    }
    void stencil(const std::string& src,const std::string& dest,LanePool& lanes){
        auto& f=as<Field>(src);Field out=f;
        tiles(f.cells.size(),lanes,[&](size_t i){size_t r=i/f.cols,c=i%f.cols;int64_t sum=f.cells[i];
            if(r)sum=arithmetic(sum,f.cells[i-f.cols],Arithmetic::Add);
            if(r+1<f.rows)sum=arithmetic(sum,f.cells[i+f.cols],Arithmetic::Add);
            if(c)sum=arithmetic(sum,f.cells[i-1],Arithmetic::Add);
            if(c+1<f.cols)sum=arithmetic(sum,f.cells[i+1],Arithmetic::Add);
            out.cells[i]=sum;});set(dest,std::move(out));
    }
    void region(const std::string& src,const std::string& dest,size_t r,size_t c,size_t rows,size_t cols){
        auto& f=as<Field>(src);if(r>f.rows||c>f.cols||!rows||!cols||rows>f.rows-r||cols>f.cols-c)throw std::runtime_error("field region out of bounds");
        std::vector<int64_t> cells;cells.reserve(rows*cols);for(size_t i=0;i<rows;++i)for(size_t j=0;j<cols;++j)cells.push_back(f.cells[(r+i)*f.cols+c+j]);field(dest,rows,cols,std::move(cells));
    }
    void put(const std::string& name,size_t row,size_t col,int64_t value){
        Field copy=as<Field>(name);if(row>=copy.rows||col>=copy.cols)throw std::runtime_error("field bounds");copy.cells[row*copy.cols+col]=value;set(name,std::move(copy));
    }
    void matmul(const std::string& x,const std::string& y,const std::string& dest,LanePool& lanes){
        auto& a=as<Field>(x);auto& b=as<Field>(y);
        if(a.cols!=b.rows||a.rows>MAX/b.cols||a.rows*b.cols>100000000/a.cols)throw std::runtime_error("matrix shape or work budget");
        Field out{a.rows,b.cols,std::vector<int64_t>(a.rows*b.cols)};
        tiles(out.cells.size(),lanes,[&](size_t i){auto r=i/b.cols,c=i%b.cols;int64_t acc=0;
            for(size_t k=0;k<a.cols;++k)acc=arithmetic(acc,arithmetic(a.cells[r*a.cols+k],b.cells[k*b.cols+c],Arithmetic::Mul),Arithmetic::Add);
            out.cells[i]=acc;
        });set(dest,std::move(out));
    }
    void convolution(const std::string& src,const std::string& kernel,const std::string& dest,LanePool& lanes){
        auto& a=as<Field>(src);auto& k=as<Field>(kernel);
        if(k.rows%2==0||k.cols%2==0||k.rows>15||k.cols>15||a.cells.size()>100000000/k.cells.size())throw std::runtime_error("convolution shape or budget");
        Field out=a;
        tiles(out.cells.size(),lanes,[&](size_t i){
            int64_t r=static_cast<int64_t>(i/a.cols),c=static_cast<int64_t>(i%a.cols),acc=0;
            for(size_t y=0;y<k.rows;++y)for(size_t x=0;x<k.cols;++x){
                auto yy=r+static_cast<int64_t>(y)-static_cast<int64_t>(k.rows/2),xx=c+static_cast<int64_t>(x)-static_cast<int64_t>(k.cols/2);
                if(yy>=0&&xx>=0&&yy<static_cast<int64_t>(a.rows)&&xx<static_cast<int64_t>(a.cols))
                    acc=arithmetic(acc,arithmetic(a.cells[static_cast<size_t>(yy)*a.cols+static_cast<size_t>(xx)],k.cells[(k.rows-y-1)*k.cols+k.cols-x-1],Arithmetic::Mul),Arithmetic::Add);
            }
            out.cells[i]=acc;
        });set(dest,std::move(out));
    }
    int64_t sum(const std::string& src)const{int64_t out=0;for(auto x:as<Field>(src).cells)out=arithmetic(out,x,Arithmetic::Add);return out;}
    void float_fill(const std::string& name,size_t r,size_t c,double v){
        if(!r||!c||r>MAX/c||!std::isfinite(v))throw std::runtime_error("invalid float field");
        set(name,FloatField{r,c,std::vector<double>(r*c,v)});
    }
    void float_map(const std::string& src,const std::string& dst,const std::string& op,double scalar,LanePool& lanes,const std::string& right={}){
        auto& a=as<FloatField>(src);const FloatField* b=right.empty()?nullptr:&as<FloatField>(right);
        if(b&&(a.rows!=b->rows||a.cols!=b->cols))throw std::runtime_error("float field shape mismatch");
        FloatField out=a;size_t count=(a.cells.size()+4095)/4096;std::vector<std::exception_ptr> errors(count);
        lanes.run(count,[&](size_t j){try{size_t i=j*4096;vector_map(a.cells.data()+i,b?b->cells.data()+i:nullptr,out.cells.data()+i,std::min(size_t(4096),a.cells.size()-i),scalar,op);}catch(...){errors[j]=std::current_exception();}});
        for(auto& err:errors)if(err)std::rethrow_exception(err);
        set(dst,std::move(out));
    }
    void float_put(const std::string& name,size_t r,size_t c,double value){
        auto out=as<FloatField>(name);if(r>=out.rows||c>=out.cols||!std::isfinite(value))throw std::runtime_error("float field bounds or value");out.cells[r*out.cols+c]=value;set(name,std::move(out));
    }
    void float_region(const std::string& src,const std::string& dest,size_t r,size_t c,size_t rows,size_t cols){
        const auto& f=as<FloatField>(src);if(r>f.rows||c>f.cols||!rows||!cols||rows>f.rows-r||cols>f.cols-c)throw std::runtime_error("float field region out of bounds");
        FloatField out{rows,cols,{}};out.cells.reserve(rows*cols);for(size_t i=0;i<rows;++i)out.cells.insert(out.cells.end(),f.cells.begin()+(r+i)*f.cols+c,f.cells.begin()+(r+i)*f.cols+c+cols);set(dest,std::move(out));
    }
    void float_transform(const std::string& src,const std::string& other,const std::string& dest,const std::string& op,LanePool& lanes){
        const auto& a=as<FloatField>(src);const FloatField* b=op=="floatstencil"?nullptr:&as<FloatField>(other);
        FloatField out=a;
        if(op=="floatmatmul"){if(a.cols!=b->rows||a.rows>MAX/b->cols||a.rows*b->cols>100000000/a.cols)throw std::runtime_error("matrix shape or work budget");out={a.rows,b->cols,std::vector<double>(a.rows*b->cols)};}
        if(op=="floatconvolve"&&(b->rows%2==0||b->cols%2==0||b->rows>15||b->cols>15||a.cells.size()>100000000/b->cells.size()))throw std::runtime_error("convolution shape or budget");
        tiles(out.cells.size(),lanes,[&](size_t i){
            size_t r=i/out.cols,c=i%out.cols;double v=0;
            if(op=="floatmatmul"){for(size_t k=0;k<a.cols;++k)v+=a.cells[r*a.cols+k]*b->cells[k*b->cols+c];}
            else if(op=="floatstencil"){v=a.cells[i];if(r)v+=a.cells[i-a.cols];if(r+1<a.rows)v+=a.cells[i+a.cols];if(c)v+=a.cells[i-1];if(c+1<a.cols)v+=a.cells[i+1];}
            else{for(size_t y=0;y<b->rows;++y)for(size_t x=0;x<b->cols;++x){auto yy=int64_t(r)+int64_t(y)-int64_t(b->rows/2),xx=int64_t(c)+int64_t(x)-int64_t(b->cols/2);if(yy>=0&&xx>=0&&yy<int64_t(a.rows)&&xx<int64_t(a.cols))v+=a.cells[size_t(yy)*a.cols+size_t(xx)]*b->cells[(b->rows-y-1)*b->cols+b->cols-x-1];}}
            if(!std::isfinite(v))throw std::runtime_error("nonfinite field result");
            out.cells[i]=v;
        });set(dest,std::move(out));
    }
    double float_sum(const std::string& src)const{double out=0;for(auto x:as<FloatField>(src).cells)out+=x;if(!std::isfinite(out))throw std::runtime_error("nonfinite field sum");return out;}
    void record_set(const std::string& src,const std::string& key,const std::string& value,const std::string& dest){auto r=as<Record>(src);r.insert_or_assign(key,get(value));set(dest,std::move(r));}
    void record(const std::string& name,const std::vector<std::pair<std::string,std::string>>& fields){Record out;for(auto& x:fields)if(!out.emplace(x.first,get(x.second)).second)throw std::runtime_error("duplicate record field");set(name,std::move(out));}
    void record_get(const std::string& src,const std::string& key,const std::string& dest){put_ref(dest,as<Record>(src).at(key));}
    template<class F> static void tiles(size_t n,LanePool& lanes,F&& f){
        size_t count=(n+4095)/4096;std::vector<std::exception_ptr> errors(count);
        lanes.run(count,[&](size_t t){try{for(size_t i=t*4096;i<std::min(n,(t+1)*4096);++i)f(i);}catch(...){errors[t]=std::current_exception();}});
        for(auto& e:errors)if(e)std::rethrow_exception(e);
    }
    std::string describe(const std::string& n)const{
        auto value=get(n);return std::visit([](auto& x)->std::string{
            using T=std::decay_t<decltype(x)>;
            if constexpr(std::is_same_v<T,int64_t>)return std::to_string(x);
            else if constexpr(std::is_same_v<T,double>){std::ostringstream out;out<<std::setprecision(std::numeric_limits<double>::max_digits10)<<x;return out.str();}
            else if constexpr(std::is_same_v<T,bool>)return x?"true":"false";
            else if constexpr(std::is_same_v<T,std::string>)return x;
            else if constexpr(std::is_same_v<T,Buffer>)return "buffer bytes="+std::to_string(x.size());
            else if constexpr(std::is_same_v<T,Field>){std::string out="field "+std::to_string(x.rows)+"x"+std::to_string(x.cols)+" [";for(size_t i=0;i<std::min<size_t>(x.cells.size(),16);++i){if(i)out+=", ";out+=std::to_string(x.cells[i]);}return out+(x.cells.size()>16?", ...]":"]");}
            else if constexpr(std::is_same_v<T,FloatField>)return "float field "+std::to_string(x.rows)+"x"+std::to_string(x.cols);
            else return "record fields="+std::to_string(x.size());
        },value->data);
    }
};
