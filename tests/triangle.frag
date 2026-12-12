#version 450
#extension GL_EXT_samplerless_texture_functions : require
layout(set=0,binding=6) uniform texture2D mask;
layout(location=0) out vec4 color;
layout(location=1) out vec4 normal;
void main() { color=normal=vec4(1); if(texelFetch(mask,ivec2(0),0).r<0.5) discard; }
