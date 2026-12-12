#version 450
#extension GL_EXT_samplerless_texture_functions : require
layout(set=0,binding=6) uniform texture2D mask;
void main() { if(texelFetch(mask,ivec2(0),0).r<0.5) discard; }
