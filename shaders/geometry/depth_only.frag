#version 450

// Depth-only fragment shader of the Forward+ depth prepass (and any other
// depth-only pass): O5MPipeline always creates two shader stages, so the
// prepass binds this empty stage. No color attachment, depth comes from the
// rasterizer.

void main() {
}
