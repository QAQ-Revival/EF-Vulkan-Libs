#version 450
#extension GL_EXT_samplerless_texture_functions : require
layout(set=0,binding=6) uniform texture2D mask;
layout(set=0,binding=7) uniform texture2D alternative;
layout(set=0,binding=4) uniform Instance { vec4 config; };
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
layout(location=1) out vec4 normal;
void main() {
    if(texelFetch(mask,ivec2(0),0).r<0.5) discard;
    color=vec4(vec3(config.x),0.25);
    normal=vec4(texelFetch(alternative,ivec2(0),0).r,uv,1);
}
