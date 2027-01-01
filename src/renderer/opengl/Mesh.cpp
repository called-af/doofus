#include "Mesh.h"

Mesh::Mesh(const float *vertices, unsigned int size)
    : EBO(0), indexCount(0) {
  setupVertexArray(vertices, size);
}

Mesh::Mesh(const float *vertices, unsigned int size,
           const unsigned int *indices, unsigned int indexSize)
    : indexCount(indexSize / sizeof(unsigned int)) {
  setupVertexArray(vertices, size);

  // The element buffer binding is part of VAO state, so it must be created
  // while the VAO is bound.
  glBindVertexArray(VAO);
  glGenBuffers(1, &EBO);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, indexSize, indices, GL_STATIC_DRAW);
  glBindVertexArray(0);
}

void Mesh::setupVertexArray(const float *vertices, unsigned int size) {
  // Vertex layout: [x, y, z, u, v, textureLayer, light, tintU, tintV, liquid]
  constexpr int FLOATS_PER_VERTEX = 10;

  vertexCount = size / (10 * sizeof(float));
  bufferCapacity = size;

  glGenVertexArrays(1, &VAO);
  glGenBuffers(1, &VBO);

  glBindVertexArray(VAO);

  glBindBuffer(GL_ARRAY_BUFFER, VBO);
  glBufferData(GL_ARRAY_BUFFER, size, vertices, GL_DYNAMIC_DRAW);

  // position
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, FLOATS_PER_VERTEX * sizeof(float), (void *)0);
  glEnableVertexAttribArray(0);

  // uv
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, FLOATS_PER_VERTEX * sizeof(float),
                        (void *)(3 * sizeof(float)));
  glEnableVertexAttribArray(1);

  // layer
  glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, FLOATS_PER_VERTEX * sizeof(float),
                        (void *)(5 * sizeof(float)));
  glEnableVertexAttribArray(2);

  // light
  glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, FLOATS_PER_VERTEX * sizeof(float),
                        (void *)(6 * sizeof(float)));
  glEnableVertexAttribArray(3);

  // biome colormap tint uv (temperature, humidity)
  glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, FLOATS_PER_VERTEX * sizeof(float),
                        (void *)(7 * sizeof(float)));
  glEnableVertexAttribArray(4);

  // liquid id (0 = solid, otherwise LiquidType)
  glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, FLOATS_PER_VERTEX * sizeof(float),
                        (void *)(9 * sizeof(float)));
  glEnableVertexAttribArray(5);

  glBindVertexArray(0);
}

void Mesh::update(const float *vertices, unsigned int size) {
  vertexCount = size / (10 * sizeof(float));

  glBindBuffer(GL_ARRAY_BUFFER, VBO);
  if (size > bufferCapacity) {
    bufferCapacity = size;
    glBufferData(GL_ARRAY_BUFFER, bufferCapacity, nullptr, GL_DYNAMIC_DRAW);
  }
  glBufferSubData(GL_ARRAY_BUFFER, 0, size, vertices);
}

void Mesh::draw() {
  glBindVertexArray(VAO);
  if (indexCount > 0)
    glDrawElements(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, 0);
  else
    glDrawArrays(GL_TRIANGLES, 0, vertexCount);
}

Mesh::~Mesh() {
  glDeleteVertexArrays(1, &VAO);
  glDeleteBuffers(1, &VBO);
  if (EBO != 0)
    glDeleteBuffers(1, &EBO);
}
