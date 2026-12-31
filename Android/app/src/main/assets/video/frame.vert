attribute vec2 aPosition;
varying mediump vec2 vUv;
void main() {
    gl_Position = vec4(aPosition, 0.0, 1.0);
    // Native frames start at the top left. Texture row zero is the first uploaded row.
    vUv = vec2(aPosition.x + 1.0, 1.0 - aPosition.y) * 0.5;
}
