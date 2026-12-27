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
    vec2 sampleUv = fragTexCoord;
    vec2 centered = fragTexCoord * 2.0 - 1.0;
    float radiusSquared = dot(centered, centered);

    // Mild barrel curvature, scaled in internal pixels rather than window pixels.
    sampleUv += centered * (0.006 * crt * radiusSquared);
    vec2 chromaOffset = vec2(0.65 * crt / max(resolution.x, 1.0), 0.0) * centered.x;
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
        // Alternating scan rows are intentionally weak at the default setting.
        float scanRow = mod(floor(gl_FragCoord.y), 2.0);
        float scanGain = 1.0 - 0.075 * crt * scanRow;

        // A restrained RGB phosphor grille: one subpixel phase per internal pixel.
        float stripe = mod(floor(gl_FragCoord.x), 3.0);
        vec3 phosphor = vec3(1.0);
        if (stripe < 1.0) {
            phosphor = vec3(1.0, 1.0 - 0.05 * crt, 1.0 - 0.05 * crt);
        } else if (stripe < 2.0) {
            phosphor = vec3(1.0 - 0.05 * crt, 1.0, 1.0 - 0.05 * crt);
        } else {
            phosphor = vec3(1.0 - 0.05 * crt, 1.0 - 0.05 * crt, 1.0);
        }

        float edgeDistance = min(min(sampleUv.x, 1.0 - sampleUv.x),
                                 min(sampleUv.y, 1.0 - sampleUv.y));
        float screenMask = smoothstep(0.0, 0.012, edgeDistance);
        outColor *= scanGain * mix(vec3(1.0), phosphor, crt) * mix(1.0, screenMask, crt);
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
