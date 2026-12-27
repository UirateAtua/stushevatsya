#version 330
in vec2 fragTexCoord;

out vec4 finalColor;

uniform sampler2D texture0;
uniform vec2 resolution;
uniform float brightness;
uniform float gamma;
uniform float quantizeAmount;
uniform float vignetteAmount;
uniform float crtAmount;
uniform float scareFlicker;

const float bayer[16] = float[16](
    0.0, 8.0, 2.0, 10.0,
    12.0, 4.0, 14.0, 6.0,
    3.0, 11.0, 1.0, 9.0,
    15.0, 7.0, 13.0, 5.0
);

void main() {
    float crt = clamp(crtAmount, 0.0, 1.0);
    vec2 centered = fragTexCoord * 2.0 - 1.0;
    float radiusSquared = dot(centered, centered);

    // Barrel curvature: corners pull past the source edge so the tube mask
    // clips them to black. Scaled in UV space so it reads at the internal size.
    vec2 sampleUv = fragTexCoord + centered * (0.040 * crt * radiusSquared);
    // Edge-weighted horizontal chroma split (several internal pixels at max).
    vec2 chromaOffset = vec2(2.4 * crt / max(resolution.x, 1.0), 0.0) * centered.x;
    vec3 c = vec3(
        texture(texture0, sampleUv + chromaOffset).r,
        texture(texture0, sampleUv).g,
        texture(texture0, sampleUv - chromaOffset).b
    );
    c = max(c, vec3(0.0)) * brightness;
    c = pow(c, vec3(1.0 / max(gamma, 0.01)));

    int px = int(gl_FragCoord.x) % 4;
    int py = int(gl_FragCoord.y) % 4;
    float b = (bayer[py * 4 + px] + 0.5) / 16.0;
    vec3 clamped = clamp(c, vec3(0.0), vec3(1.0));
    vec3 q = floor(clamped * 31.0 + b) / 31.0;
    vec3 outColor = mix(clamped, q, clamp(quantizeAmount, 0.0, 1.0));

    if (vignetteAmount > 0.0) {
        float shade = clamp(1.0 - vignetteAmount * radiusSquared * 0.35, 0.0, 1.0);
        outColor *= shade;
    }

    if (crt > 0.0) {
        // Alternating scan rows: clearly visible at the default amount.
        float scanRow = mod(floor(gl_FragCoord.y), 2.0);
        float scanGain = 1.0 - 0.30 * crt * scanRow;

        // RGB phosphor grille: one subpixel phase per internal pixel.
        float stripe = mod(floor(gl_FragCoord.x), 3.0);
        vec3 phosphor = vec3(1.0);
        if (stripe < 1.0) {
            phosphor = vec3(1.0, 1.0 - 0.10 * crt, 1.0 - 0.10 * crt);
        } else if (stripe < 2.0) {
            phosphor = vec3(1.0 - 0.10 * crt, 1.0, 1.0 - 0.10 * crt);
        } else {
            phosphor = vec3(1.0 - 0.10 * crt, 1.0 - 0.10 * crt, 1.0);
        }

        // Rounded tube mask; samples past the curved edge fade to black.
        float edgeDistance = min(min(sampleUv.x, 1.0 - sampleUv.x),
                                 min(sampleUv.y, 1.0 - sampleUv.y));
        float screenMask = smoothstep(-0.002, 0.008, edgeDistance);
        // Gentle corner falloff for tube depth.
        float tubeShade = clamp(1.0 - 0.10 * crt * radiusSquared, 0.55, 1.0);
        outColor *= scanGain * mix(vec3(1.0), phosphor, crt) * mix(1.0, screenMask, crt) * tubeShade;
    }

    float scare = clamp(scareFlicker, 0.0, 1.0);
    if (scare > 0.0) {
        float edge = radiusSquared;
        float blackout = 1.0 - 0.48 * scare;
        float tunnel = clamp(1.0 - edge * 0.22 * scare, 0.72, 1.0);
        outColor *= blackout * tunnel;
    }

    finalColor = vec4(outColor, 1.0);
}
