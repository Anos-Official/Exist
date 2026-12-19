#pragma once
// Capture nondeterministic observations at the controller boundary. Replay
// validates operation order and arguments and supplies the captured bytes.
class ReplayTape{
    struct Event{std::string key;bool present;DataBank::Buffer bytes;};
    std::vector<Event> events;size_t cursor=0,bytes=0;
    enum class Mode{Off,Record,Replay};Mode mode=Mode::Off;
public:
    bool recording()const{return mode==Mode::Record;}
    bool replaying()const{return mode==Mode::Replay;}
    void start(){events.clear();cursor=bytes=0;mode=Mode::Record;}
    void add(std::string key,bool present,DataBank::Buffer data){
        if(!recording())return;
        if(events.size()>=10000||key.size()+data.size()>400000-bytes)throw std::runtime_error("tape budget");
        bytes+=key.size()+data.size();events.push_back({std::move(key),present,std::move(data)});
    }
    std::optional<DataBank::Buffer> take(const std::string& key){
        if(!replaying()||cursor>=events.size()||events[cursor].key!=key)throw std::runtime_error("tape event mismatch: "+key);
        auto& event=events[cursor++];if(!event.present)return {};return event.bytes;
    }
    static std::string hash(const DataBank::Buffer& data){uint64_t h=1469598103934665603ull;for(auto b:data){h^=b;h*=1099511628211ull;}return std::to_string(h);}
    bool submit(const std::string& key,const DataBank::Buffer& data={}){
        auto k="submit "+key+" "+hash(data);
        if(replaying()){take(k);return false;}add(k,true,{});return true;
    }
    std::optional<DataBank::Buffer> poll(const std::string& key,AsyncHost& host,const std::string& job,bool wait){
        if(replaying())return take(key);
        auto result=host.poll(job,wait);add(key,bool(result),result.value_or(DataBank::Buffer{}));return result;
    }
    void verify(const std::string& key,const std::string& value){
        DataBank::Buffer b(value.begin(),value.end());
        if(replaying()){auto expected=take(key);if(!expected||*expected!=b)throw std::runtime_error("tape deterministic event mismatch");}
        else add(key,true,std::move(b));
    }
    int64_t clock(){
        constexpr auto key="clock";if(replaying()){auto b=take(key);if(!b)throw std::runtime_error("invalid clock tape");return Searches::integer(std::string(b->begin(),b->end()));}
        auto now=static_cast<int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
        auto text=std::to_string(now);add(key,true,DataBank::Buffer(text.begin(),text.end()));return now;
    }
    DataBank::Buffer save()const{
        if(!recording())throw std::runtime_error("tape not recording");
        std::ostringstream o;o<<"EXA-TAPE-1 "<<events.size()<<'\n';
        for(auto& ev:events){o<<std::quoted(ev.key)<<' '<<ev.present<<' '<<ev.bytes.size()<<' ';for(auto b:ev.bytes)o<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(b);o<<std::dec<<'\n';}
        auto s=o.str();return DataBank::Buffer(s.begin(),s.end());
    }
    void load(const DataBank::Buffer& data){
        std::istringstream in(std::string(data.begin(),data.end()));std::string magic;size_t count;
        if(!(in>>magic>>count)||magic!="EXA-TAPE-1"||count>10000)throw std::runtime_error("invalid tape");
        start();
        for(size_t i=0;i<count;++i){std::string key,hex;bool present;size_t n;if(!(in>>std::quoted(key)>>present>>n)||n>400000)throw std::runtime_error("invalid tape event");
            if(n&&(!(in>>hex)||hex.size()!=n*2))throw std::runtime_error("invalid tape payload");
            DataBank::Buffer b;for(size_t j=0;j<n;++j){size_t used=0;auto value=std::stoul(hex.substr(j*2,2),&used,16);if(used!=2)throw std::runtime_error("invalid tape hex");b.push_back(static_cast<uint8_t>(value));}
            add(std::move(key),present,std::move(b));
        }
        in>>std::ws;if(!in.eof())throw std::runtime_error("trailing tape data");mode=Mode::Replay;
    }
    bool complete()const{return replaying()&&cursor==events.size();}
    void stop(){mode=Mode::Off;events.clear();cursor=bytes=0;}
};
