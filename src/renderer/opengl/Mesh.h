#pragma once

#include <glad/gl.h>

class Mesh {
public:
    GLuint VAO;
    GLuint VBO;
    GLuint EBO;
    int vertexCount;
    int indexCount;
    unsigned int bufferCapacity;

    // Unindexed mesh (regular full-detail chunks)
    Mesh(const float* vertices, unsigned int size);

    // Indexed mesh (LOD tiles: 4 vertices + 6 indices per quad)
    Mesh(const float* vertices, unsigned int size,
         const unsigned int* indices, unsigned int indexSize);

    ~Mesh();

    void update(const float* vertices, unsigned int size);
    void draw();

private:
    void setupVertexArray(const float* vertices, unsigned int size);
};
