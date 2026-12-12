#version 450
#extension GL_EXT_samplerless_texture_functions : require
layout(set=0,binding=6) uniform texture2D mask;
layout(set=0,binding=7) uniform texture2D alternative;
layout(set=0,binding=4) uniform Instance { vec4 config; };
layout(location=0) out vec4 color;
layout(location=1) out vec4 normal;
void main() { color=normal=vec4(config.x); if(texelFetch(mask,ivec2(0),0).r<0.5) discard; normal.r=texelFetch(alternative,ivec2(0),0).r; }
