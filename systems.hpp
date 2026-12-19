#pragma once
#include "exa_adapter.h"
class Systems {
    Slots& s;
    struct Channel{size_t limit;std::string signal;std::deque<Id> queue;};
    std::map<std::string,Channel> channels;
    std::map<std::string,uint64_t> pulses;
    std::map<std::string,exa_buffer_adapter> adapters;
    std::optional<std::filesystem::path> file_root;
    static constexpr size_t MAX_BYTES=1000000;
    std::filesystem::path allowed(const std::string& relative)const{
        if(!file_root)throw std::runtime_error("file capability denied");
        std::filesystem::path path(relative);
        if(path.is_absolute())throw std::runtime_error("file path must be relative");
        auto target=std::filesystem::weakly_canonical(*file_root/path);
        auto root_it=file_root->begin(),it=target.begin();
        for(;root_it!=file_root->end();++root_it,++it)if(it==target.end()||*root_it!=*it)throw std::runtime_error("file capability escape");
        if(it==target.end())throw std::runtime_error("file path must name a file");
        return target;
    }
    Id count(size_t n){return s.e.a.term("Count",{s.e.a.atom(std::to_string(n))});}
public:
    explicit Systems(Slots& slots,std::optional<std::filesystem::path> root={}):s(slots){
        if(root){auto path=std::filesystem::canonical(*root);if(!std::filesystem::is_directory(path))throw std::runtime_error("file capability must be directory");file_root=path;}
    }
    void channel(const std::string& name,size_t capacity,const std::string& signal){
        if(!capacity||capacity>100000||channels.count(name))throw std::runtime_error("invalid channel");
        for(auto& c:channels)if(c.second.signal==signal)throw std::runtime_error("channel signal already used");
        auto id=count(0);auto it=channels.emplace(name,Channel{capacity,signal,{}}).first;try{s.set(signal,id);}catch(...){channels.erase(it);throw;}
    }
    bool send(const std::string& name,Id value){
        auto& c=channels.at(name);if(!s.e.a.valid(value))throw std::runtime_error("invalid channel message");
        if(c.queue.size()==c.limit)return false;
        auto signal=count(c.queue.size()+1);c.queue.push_back(value);try{s.set(c.signal,signal);}catch(...){c.queue.pop_back();throw;}return true;
    }
    bool recv(const std::string& name,const std::string& dest){
        auto& c=channels.at(name);if(dest==c.signal)throw std::runtime_error("receive destination conflicts with signal");
        if(c.queue.empty())return false;
        auto signal=count(c.queue.size()-1);
        Id ids[]{c.queue.front(),signal};s.commit_creating({dest,c.signal},ids);
        c.queue.pop_front();return true;
    }
    void pulse(const std::string& slot,Id value){
        auto& n=pulses[slot];if(n==UINT64_MAX)throw std::runtime_error("pulse counter exhausted");
        auto id=s.e.a.term("Pulse",{s.e.a.atom(std::to_string(n+1)),value});s.set(slot,id);++n;
    }
    std::vector<Id> roots()const{std::vector<Id> out;for(auto& c:channels)out.insert(out.end(),c.second.queue.begin(),c.second.queue.end());return out;}
    void register_adapter(const std::string& name,exa_buffer_adapter callback){
        if(!callback||adapters.count(name))throw std::runtime_error("invalid adapter registration");
        adapters.emplace(name,callback);
    }
    DataBank::Buffer call(const std::string& name,const DataBank::Buffer& input)const{
        auto it=adapters.find(name);if(it==adapters.end())throw std::runtime_error("adapter capability denied");
        if(input.size()>MAX_BYTES)throw std::runtime_error("adapter input budget");
        DataBank::Buffer output(MAX_BYTES);size_t size=output.size();
        int status=it->second(input.data(),input.size(),output.data(),&size);
        if(status||size>MAX_BYTES)throw std::runtime_error("adapter error "+std::to_string(status));
        output.resize(size);return output;
    }
    DataBank::Buffer read(const std::string& file)const{
        auto path=allowed(file);if(!std::filesystem::is_regular_file(path))throw std::runtime_error("file must be regular");
        auto size=std::filesystem::file_size(path);if(size>MAX_BYTES)throw std::runtime_error("file budget exceeded");
        std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("file read failed");
        DataBank::Buffer buffer(static_cast<size_t>(size));if(size&&!in.read(reinterpret_cast<char*>(buffer.data()),static_cast<std::streamsize>(size)))throw std::runtime_error("file changed during read");
        return buffer;
    }
    void write(const std::string& file,const DataBank::Buffer& value)const{
        auto path=allowed(file);if(value.size()>MAX_BYTES)throw std::runtime_error("file budget exceeded");
        if(std::filesystem::exists(path)&&!std::filesystem::is_regular_file(path))throw std::runtime_error("destination must be regular file");
        std::ofstream out(path,std::ios::binary|std::ios::trunc);if(!out)throw std::runtime_error("file write failed");
        if(!value.empty())out.write(reinterpret_cast<const char*>(value.data()),static_cast<std::streamsize>(value.size()));
        out.flush();if(!out)throw std::runtime_error("file write failed");
    }
};
class Journal {
    Engine& e;
    struct Entry{Id root;std::vector<Id> steps;size_t revision;bool terminal;bool typed;};
    std::map<std::string,Entry> entries;
public:
    explicit Journal(Engine& engine):e(engine){}
    void record(const std::string& name,Id root,size_t limit){
        if(limit>1000)throw std::runtime_error("trace budget");
        Entry entry{root,{},e.code.size(),false,e.intrinsics};Id current=root;
        for(size_t i=0;i<limit;++i){auto next=e.step(current);if(!next){entry.terminal=true;break;}current=*next;entry.steps.push_back(current);}
        entries.insert_or_assign(name,std::move(entry));
    }
    bool replay(const std::string& name){
        auto& entry=entries.at(name);if(entry.revision!=e.code.size()||entry.typed!=e.intrinsics)throw std::runtime_error("journal rule or intrinsic mode changed");
        Id root=entry.root;
        for(auto expected:entry.steps){auto next=e.step(root);if(!next||!e.a.equal(*next,expected))return false;root=*next;}
        return !entry.terminal||!e.step(root);
    }
    std::vector<Id> roots()const{std::vector<Id> out;for(auto& e:entries){out.push_back(e.second.root);out.insert(out.end(),e.second.steps.begin(),e.second.steps.end());}return out;}
    std::string show(const std::string& name)const{
        auto& entry=entries.at(name);std::string out=e.a.show(entry.root);
        for(auto id:entry.steps)out+="\n  => "+e.a.show(id);
        return out+(entry.terminal?"\n  normal form":"\n  budget boundary");
    }
};
inline bool expr_equal(const Expr& x,const Expr& y){
    if(x.var!=y.var||x.tag!=y.tag||x.args.size()!=y.args.size())return false;
    for(size_t i=0;i<x.args.size();++i)if(!expr_equal(x.args[i],y.args[i]))return false;
    return true;
}
inline size_t shadowed_rules(const Engine& e){
    size_t count=0;
    for(size_t i=0;i<e.rules.size();++i)for(size_t j=0;j<i;++j)
        if(e.rules[j].before.var>=0||expr_equal(e.rules[j].before,e.rules[i].before)){++count;break;}
    return count;
}

extern "C" inline int exa_reverse_buffer(const uint8_t* input,size_t input_size,uint8_t* output,size_t* output_size){
    if(input_size>*output_size)return 1;
    for(size_t i=0;i<input_size;++i)output[i]=input[input_size-i-1];
    *output_size=input_size;return 0;
}
