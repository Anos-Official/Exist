#pragma once
// Explicit trusted host capabilities. Script code cannot load libraries or
// select arbitrary network destinations; only the invocation grants them.
class DynamicAdapter {
#if defined(_WIN32)
    HMODULE handle=nullptr;
#else
    void* handle=nullptr;
#endif
public:
    exa_buffer_adapter callback=nullptr;
    explicit DynamicAdapter(const std::string& path){
#if defined(_WIN32)
        handle=LoadLibraryW(std::filesystem::canonical(path).wstring().c_str());
        if(handle)callback=reinterpret_cast<exa_buffer_adapter>(GetProcAddress(handle,"exa_adapter_call"));
#else
        handle=dlopen(std::filesystem::canonical(path).c_str(),RTLD_NOW|RTLD_LOCAL);
        if(handle){void* symbol=dlsym(handle,"exa_adapter_call");static_assert(sizeof(symbol)==sizeof(callback),"function pointer size");std::memcpy(&callback,&symbol,sizeof(callback));}
#endif
        if(!callback){close();throw std::runtime_error("adapter library missing exa_adapter_call");}
    }
    ~DynamicAdapter(){close();}
    DynamicAdapter(const DynamicAdapter&)=delete;
    void close(){
        if(handle){
#if defined(_WIN32)
            FreeLibrary(handle);
#else
            dlclose(handle);
#endif
            handle=nullptr;
        }
    }
};
inline DataBank::Buffer loopback_request(uint16_t port,const DataBank::Buffer& input,const std::string& endpoint="127.0.0.1"){
    if(!port||input.size()>1000000)throw std::runtime_error("network capability or input budget");
#if defined(_WIN32)
    WSADATA data;if(WSAStartup(MAKEWORD(2,2),&data))throw std::runtime_error("socket init failed");
    struct Cleanup{~Cleanup(){WSACleanup();}} cleanup;
    using Socket=SOCKET;constexpr Socket invalid=INVALID_SOCKET;
    auto close_socket=[](Socket s){closesocket(s);};
#else
    using Socket=int;constexpr Socket invalid=-1;
    auto close_socket=[](Socket s){close(s);};
#endif
    Socket sock=socket(AF_INET,SOCK_STREAM,0);if(sock==invalid)throw std::runtime_error("socket failed");
    struct Guard{Socket s;decltype(close_socket)& close;~Guard(){close(s);}} guard{sock,close_socket};
#if defined(_WIN32)
    DWORD timeout=2000;
    setsockopt(sock,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));
    setsockopt(sock,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));
#else
    timeval timeout{2,0};
    setsockopt(sock,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
    setsockopt(sock,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
#ifdef SO_NOSIGPIPE
    int one=1;setsockopt(sock,SOL_SOCKET,SO_NOSIGPIPE,&one,sizeof(one));
#endif
#endif
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(port);if(inet_pton(AF_INET,endpoint.c_str(),&addr.sin_addr)!=1)throw std::runtime_error("invalid IPv4 endpoint");
    if(connect(sock,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))!=0)throw std::runtime_error("loopback connect failed");
    size_t sent=0;
    while(sent<input.size()){
#if defined(MSG_NOSIGNAL)
        int flags=MSG_NOSIGNAL;
#else
        int flags=0;
#endif
        auto n=send(sock,reinterpret_cast<const char*>(input.data()+sent),static_cast<int>(input.size()-sent),flags);
        if(n<=0)throw std::runtime_error("network send failed");
        sent+=static_cast<size_t>(n);
    }
#if defined(_WIN32)
    shutdown(sock,SD_SEND);
#else
    shutdown(sock,SHUT_WR);
#endif
    DataBank::Buffer out;std::array<char,8192> buf{};
    for(;;){auto n=recv(sock,buf.data(),static_cast<int>(buf.size()),0);if(n<0)throw std::runtime_error("network receive failed");if(!n)break;
        if(static_cast<size_t>(n)>1000000-out.size())throw std::runtime_error("network response budget");
        out.insert(out.end(),buf.begin(),buf.begin()+n);
    }
    return out;
}
class AsyncHost {
    Systems& systems;
    std::map<std::string,std::future<DataBank::Buffer>> jobs;
    std::optional<uint16_t> port;std::string endpoint;
    template<class F>void submit(const std::string& name,F fn){
        if(jobs.size()>=16||jobs.count(name))throw std::runtime_error("async request budget or duplicate");
        jobs.emplace(name,std::async(std::launch::async,std::move(fn)));
    }
public:
    AsyncHost(Systems& s,std::optional<uint16_t> p,const std::string& ip="127.0.0.1"):systems(s),port(p),endpoint(ip){}
    void read(const std::string& job,const std::string& file){submit(job,[this,file]{return systems.read(file);});}
    void write(const std::string& job,const std::string& file,DataBank::Buffer data){submit(job,[this,file,data=std::move(data)]{systems.write(file,data);return DataBank::Buffer{};});}
    void adapter(const std::string& job,const std::string& name,DataBank::Buffer data){submit(job,[this,name,data=std::move(data)]{return systems.call(name,data);});}
    void network(const std::string& job,DataBank::Buffer data){
        if(!port)throw std::runtime_error("loopback capability denied");
        auto p=*port;auto ip=endpoint;submit(job,[p,ip,data=std::move(data)]{return loopback_request(p,data,ip);});
    }
    std::optional<DataBank::Buffer> poll(const std::string& name,bool wait){
        auto it=jobs.find(name);if(it==jobs.end())throw std::runtime_error("unknown host request");
        if(!wait&&it->second.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return {};
        auto result=std::move(it->second);jobs.erase(it);return result.get();
    }
};
