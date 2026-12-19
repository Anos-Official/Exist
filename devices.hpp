#pragma once
inline DataBank::Buffer wav_pcm16(const DataBank::Buffer& raw,size_t rate,size_t channels){
    if(rate<8000||rate>192000||channels<1||channels>2||raw.size()%(channels*2)||raw.size()>999956)throw std::runtime_error("invalid PCM16 format");
    DataBank::Buffer out;auto str=[&](const char* x){for(int j=0;j<4;++j)out.push_back(uint8_t(x[j]));};
    auto word=[&](uint32_t n,unsigned count){for(unsigned i=0;i<count;++i)out.push_back(uint8_t(n>>(8*i)));};
    str("RIFF");word(uint32_t(raw.size()+36),4);str("WAVE");str("fmt ");word(16,4);word(1,2);word(uint32_t(channels),2);
    word(uint32_t(rate),4);word(uint32_t(rate*channels*2),4);word(uint32_t(channels*2),2);word(16,2);str("data");word(uint32_t(raw.size()),4);
    out.insert(out.end(),raw.begin(),raw.end());return out;
}
inline DataBank::Buffer ppm_rgb(const DataBank::Buffer& raw,size_t width,size_t height){
    if(!width||!height||width>1000||height>1000||width*height>333300||raw.size()!=width*height*3)throw std::runtime_error("invalid RGB frame");
    auto header="P6\n"+std::to_string(width)+" "+std::to_string(height)+"\n255\n";DataBank::Buffer out(header.begin(),header.end());out.insert(out.end(),raw.begin(),raw.end());return out;
}
