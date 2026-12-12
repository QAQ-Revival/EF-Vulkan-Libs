#version 450
layout(location = 0) in vec2 p;
layout(set=0,binding=4) uniform Instance { vec4 config; };
void main() { gl_Position = vec4(p*config.x,0,1); }
