// Explicit browser device bridge: call from a user gesture with a supplied
// AudioContext or canvas. No device is opened on import.
async function exaPlayPCM16(context, samples, rate, channels=1) {
    if (!(samples instanceof Int16Array)||channels<1||channels>2||samples.length%channels||rate<8000||rate>192000) throw Error("PCM format");
    await context.resume();
    const buffer=context.createBuffer(channels,samples.length/channels,rate);
    for(let ch=0;ch<channels;ch++){const out=buffer.getChannelData(ch);for(let i=0;i<out.length;i++)out[i]=samples[i*channels+ch]/32768;}
    const source=context.createBufferSource();source.buffer=buffer;source.connect(context.destination);
    return new Promise(resolve=>{source.onended=()=>{source.disconnect();resolve();};source.start();});
}
function exaDrawRGB(canvas, rgb, width, height) {
    if (!(rgb instanceof Uint8Array)||width<1||height<1||width*height>1000000||rgb.length!==width*height*3)throw Error("RGB frame");
    canvas.width=width;canvas.height=height;const ctx=canvas.getContext("2d"),img=ctx.createImageData(width,height);
    for(let i=0;i<width*height;i++){img.data[i*4]=rgb[i*3];img.data[i*4+1]=rgb[i*3+1];img.data[i*4+2]=rgb[i*3+2];img.data[i*4+3]=255;}
    ctx.putImageData(img,0,0);
}
if(typeof module!=="undefined")module.exports={exaPlayPCM16,exaDrawRGB};
