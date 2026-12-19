#pragma once
// A shared, persistent bulk execution pool. No user code runs outside a barrier.
// The controller participates as lane zero; the other lanes are OS threads.
class LanePool {
    std::vector<std::thread> threads;
    std::mutex mutex;
    std::condition_variable start,finished;
    bool stopping=false;
    size_t generation=0,width=0,remaining=0,active=1;
    const std::function<void(size_t)>* action=nullptr;
    std::atomic<size_t> next{0};
    void drain(size_t index){
        if(index<width)(*action)(index);
        if(width>active)for(;;){size_t chunk=std::max<size_t>(1,std::min<size_t>(16,width/(active*8)));size_t i=next.fetch_add(chunk,std::memory_order_relaxed);if(i>=width)break;for(size_t j=i;j<std::min(width,i+chunk);++j)(*action)(j);}
    }
    void worker(size_t index){
        size_t seen=0;std::unique_lock<std::mutex> lock(mutex);
        for(;;){
            start.wait(lock,[&]{return stopping||seen!=generation;});
            if(stopping)return;
            seen=generation;
            if(index>=active)continue;
            lock.unlock();drain(index);lock.lock();
            if(!--remaining)finished.notify_one();
        }
    }
    void stop(){
        {std::lock_guard<std::mutex> lock(mutex);stopping=true;}
        start.notify_all();for(auto& t:threads)t.join();
    }
public:
    explicit LanePool(size_t count){
        try{for(size_t i=1;i<count;++i)threads.emplace_back([this,i]{worker(i);});}
        catch(...){stop();throw;}
    }
    ~LanePool(){stop();}
    size_t size()const{return threads.size()+1;}
    // Jobs must catch errors internally, so no unwind can leave a live barrier.
    void run(size_t count,const std::function<void(size_t)>& fn,size_t limit=SIZE_MAX){
        if(!count)return;
        size_t use=std::min({count,size(),limit});
        if(use<2){for(size_t i=0;i<count;++i)fn(i);return;}
        std::unique_lock<std::mutex> lock(mutex);
        width=count;active=use;action=&fn;next.store(active,std::memory_order_relaxed);remaining=active-1;++generation;
        start.notify_all();lock.unlock();drain(0);lock.lock();
        finished.wait(lock,[&]{return remaining==0;});action=nullptr;
    }
};
