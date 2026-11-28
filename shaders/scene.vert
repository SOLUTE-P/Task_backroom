#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in float aKind;

uniform mat4 view;
uniform mat4 proj;

out vec3 vWorld;
out vec3 vNormal;
out vec2 vUV;
out float vKind;

void main()
{
    vWorld = aPos;
    vNormal = aNormal;
    vUV = aUV;
    vKind = aKind;
    gl_Position = proj * view * vec4(aPos, 1.0);
}
