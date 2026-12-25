#version 330 core

layout(location = 0) in vec2 aPos;

out vec3 viewRay;

void main()
{
    viewRay = vec3(aPos, 1.0);

    // Far plane: the sky is drawn after opaque terrain with GL_LEQUAL, so
    // pixels already covered by geometry are rejected before the cloud shader.
    gl_Position = vec4(aPos, 1.0, 1.0);
}