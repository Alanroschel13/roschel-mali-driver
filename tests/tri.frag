#version 450
layout(location = 0) out vec4 c;
void main() { c = vec4(fract(gl_FragCoord.x / 16.0), fract(gl_FragCoord.y / 16.0), 0.25, 0.5); }
