precision mediump float;
uniform sampler2D uFrame;
varying mediump vec2 vUv;
void main() {
    gl_FragColor = texture2D(uFrame, vUv);
}
