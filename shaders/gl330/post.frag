#version 330
in vec2 fragTexCoord;

out vec4 finalColor;

uniform sampler2D texture0;
uniform vec2 resolution;
uniform float brightness;
uniform float gamma;
uniform float quantizeAmount;
uniform float vignetteAmount;

const float bayer[16] = float[16](
    0.0, 8.0, 2.0, 10.0,
    12.0, 4.0, 14.0, 6.0,
    3.0, 11.0, 1.0, 9.0,
    15.0, 7.0, 13.0, 5.0
);

void main() {
    vec3 c = texture(texture0, fragTexCoord).rgb;
    c = max(c, vec3(0.0)) * brightness;
    c = pow(c, vec3(1.0 / max(gamma, 0.01)));

    int px = int(gl_FragCoord.x) % 4;
    int py = int(gl_FragCoord.y) % 4;
    float b = (bayer[py * 4 + px] + 0.5) / 16.0;
    vec3 clamped = clamp(c, vec3(0.0), vec3(1.0));
    vec3 q = floor(clamped * 31.0 + b) / 31.0;
    vec3 outColor = mix(clamped, q, clamp(quantizeAmount, 0.0, 1.0));

    if (vignetteAmount > 0.0) {
        vec2 centered = fragTexCoord * 2.0 - 1.0;
        float shade = clamp(1.0 - vignetteAmount * dot(centered, centered) * 0.35, 0.0, 1.0);
        outColor *= shade;
    }

    finalColor = vec4(outColor, 1.0);
}
