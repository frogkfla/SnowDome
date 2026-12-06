#version 330 core
in vec3 direction;
uniform samplerCube panorama;
out vec4 color;
void main(){
    color=vec4(texture(panorama,direction).rgb,1.0);
}
