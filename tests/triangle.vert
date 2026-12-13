#version 450
layout(location = 0) in vec2 p;
layout(location = 1) in vec2 alternate;
layout(location = 0) out vec2 uv;
layout(set=0,binding=4) uniform Instance { vec4 config; };
layout(set=0,binding=5) uniform DeviceRows { vec4 rows[17]; };
void main() { uv = p*0.5+0.5; gl_Position = vec4((p+alternate)*0.5*config.x,rows[16].y,1); }
