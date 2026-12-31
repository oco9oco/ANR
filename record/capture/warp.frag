#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 result;
layout(binding=0) uniform sampler2D src;
layout(push_constant) uniform Projection{vec2 halfTan;float yaw;float pitch;float cap;float protectedPx;} p;
void main(){
    // Source and viewport are both the full presentation extent.
    vec2 size=vec2(textureSize(src,0));
    float radius=length(gl_FragCoord.xy-.5*size);
    if(radius<=p.protectedPx){
        result=texelFetch(src,ivec2(gl_FragCoord.xy),0);
        return;
    }
    vec3 dir=vec3((2.*uv-1.)*p.halfTan,1.);
    // Vulkan image coordinates, positive down. Inverse sample from the prior camera.
    vec2 cs=cos(vec2(p.yaw,p.pitch)),sn=sin(vec2(p.yaw,p.pitch));
    dir.yz=mat2(cs.y,-sn.y,sn.y,cs.y)*dir.yz;
    dir.xz=mat2(cs.x,-sn.x,sn.x,cs.x)*dir.xz;
    vec2 prev=0.5+0.5*dir.xy/(max(dir.z,0.05)*p.halfTan);
    // Bound displacement in display pixels, including at a wide FoV.
    vec2 delta=(prev-uv)*size;
    delta*=p.cap*inversesqrt(p.cap*p.cap+dot(delta,delta));
    // Fully stable center with a wide, smooth transition. Feather the
    // perimeter to zero so the outermost HUD and image edges remain still.
    float feather=clamp(.15*size.y,48.,180.);
    vec2 border=min(uv,1.-uv);
    float blend=smoothstep(p.protectedPx,p.protectedPx+feather,radius)*smoothstep(.0,.10,min(border.x,border.y));
    result=textureLod(src,uv+delta*(blend/size),0.);
}
