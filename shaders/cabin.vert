#version 330 core
layout(location=0) in vec3 position;
uniform mat4 view, projection;
out vec3 direction;
void main(){
    direction=position;
    gl_Position=projection*view*vec4(position*32.0,1.0);
}
