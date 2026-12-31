#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 result;
layout(binding=0) uniform sampler2D src;
layout(push_constant) uniform Projection{vec2 halfTan;float yaw;float pitch;} p;
void main(){
    vec3 dir=vec3((2.*uv-1.)*p.halfTan,1.);
    // Vulkan image coordinates, positive down. Inverse sample from the prior camera.
    vec2 cs=cos(vec2(p.yaw,p.pitch)),sn=sin(vec2(p.yaw,p.pitch));
    dir.yz=mat2(cs.y,-sn.y,sn.y,cs.y)*dir.yz;
    dir.xz=mat2(cs.x,-sn.x,sn.x,cs.x)*dir.xz;
    vec2 prev=0.5+0.5*dir.xy/(max(dir.z,0.05)*p.halfTan);
    // Keep the immediate reticle region stable. HUD elsewhere is part of the source.
    float weight=smoothstep(.009,.038,length((uv-.5)*vec2(p.halfTan.x/p.halfTan.y,1)));
    result=textureLod(src,mix(uv,prev,weight),0.);
}
