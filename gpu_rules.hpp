#pragma once
// Shader is a pure, one-root rule pass. Output rows hold staged constructors
// and tagged local handles, never mutate the input graph.
inline DataBank::Buffer gpu_rules(const Engine& e){
    if(e.intrinsics)throw std::runtime_error("GPU typed intrinsics unsupported");
    if(e.code.size()>256)throw std::runtime_error("GPU rule budget");
    size_t builds=1;for(auto& c:e.code)builds=std::max(builds,c.builds.size());
    if(builds>256)throw std::runtime_error("GPU replacement budget");
    std::ostringstream o;
    o<<"const STRIDE:u32="<<(3+builds*5)<<"u;\n";
    o<<R"WGSL(@group(0) @binding(0) var<storage,read> nodes:array<u32>;
@group(0) @binding(1) var<storage,read> roots:array<u32>;
@group(0) @binding(2) var<storage,read_write> output:array<u32>;
fn eq(a0:u32,b0:u32)->u32{
 var a:array<u32,512>;var b:array<u32,512>;var n:u32=1u;var work:u32=0u;
 a[0]=a0;b[0]=b0;
 loop {
  if(n==0u){return 1u;}
  if(work>=4096u){return 2u;}work++;
  n--;let x=a[n];let y=b[n];if(x==y){continue;}
  if(x>=arrayLength(&nodes)/5u||y>=arrayLength(&nodes)/5u){return 2u;}
  let hx=nodes[x*5u];let hy=nodes[y*5u];
  if(hx!=hy){return 0u;}
  let arity=hx>>29u;if(arity>4u||n+arity>512u){return 2u;}
  for(var k:u32=0u;k<arity;k++){a[n]=nodes[x*5u+1u+k];b[n]=nodes[y*5u+1u+k];n++;}
 }
 return 2u;
}
)WGSL";
    for(size_t i=0;i<e.code.size();++i){
        auto& c=e.code[i];o<<"fn r"<<i<<"(root:u32,base:u32)->u32{var r:array<u32,"<<c.next_reg<<">;r[0]=root;\n";
        for(auto& t:c.tests){
            if(t.op==MatchOp::Equal)o<<"{let same=eq(r["<<t.src<<"],r["<<t.other<<"]);if(same!=1u){return select(0u,2u,same==2u);}}\n";
            else{
                o<<"if(r["<<t.src<<"]>=arrayLength(&nodes)/5u){return 2u;}\n";
                o<<"if(nodes[r["<<t.src<<"]*5u]!="<<(t.tag|(uint32_t(t.arity)<<29))<<"u){return 0u;}\n";
                for(size_t j=0;j<t.arity;++j)o<<"r["<<t.other+j<<"]=nodes[r["<<t.src<<"]*5u+"<<j+1<<"u];\n";
            }
        }
        size_t staged=0;
        for(auto& b:c.builds){
            if(b.constant!=NONE)o<<"r["<<b.dest<<"]="<<b.constant<<"u;\n";
            else{
                o<<"output[base+"<<3+staged*5<<"u]="<<(b.tag|(uint32_t(b.arity)<<29))<<"u;\n";
                for(size_t j=0;j<b.arity;++j)o<<"output[base+"<<4+staged*5+j<<"u]=r["<<b.args[j]<<"];\n";
                o<<"r["<<b.dest<<"]="<<(0x80000000u|uint32_t(staged))<<"u;\n";++staged;
            }
        }
        o<<"output[base+1u]=r["<<c.result<<"];output[base+2u]="<<staged<<"u;return 1u;}\n";
    }
    o<<"@compute @workgroup_size(64) fn main(@builtin(global_invocation_id) id:vec3<u32>){let i=id.x;if(i>=arrayLength(&roots)||i>=arrayLength(&output)/STRIDE){return;}let base=i*STRIDE;let root=roots[i];output[base]=0u;output[base+1u]=root;output[base+2u]=0u;\n";
    for(size_t i=0;i<e.code.size();++i)o<<"{let status=r"<<i<<"(root,base);if(status!=0u){output[base]=status;return;}}\n";
    o<<"}\n";
    auto text=o.str();return DataBank::Buffer(text.begin(),text.end());
}
