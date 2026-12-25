#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexColor;

uniform mat4 mvp;
uniform mat4 matModel;
uniform vec2 internalSize;
uniform float snapAmount;
uniform float snapCoarseness;

out vec2 fragTexCoord;
noperspective out vec2 fragTexCoordAffine;
out vec3 fragWorldPos;
out vec3 fragNormal;
out vec4 fragColor;

void main() {
    vec4 world = matModel * vec4(vertexPosition, 1.0);
    fragWorldPos = world.xyz;
    fragNormal = mat3(matModel) * vertexNormal;
    fragColor = vertexColor;
    fragTexCoord = vertexTexCoord;
    fragTexCoordAffine = vertexTexCoord;

    // PSX-style vertex snap in clip space, on the internal pixel grid.
    vec4 clip = mvp * vec4(vertexPosition, 1.0);
    if (clip.w > 0.05) {
        vec2 grid = internalSize * 0.5 / max(snapCoarseness, 0.01);
        vec2 snapped = floor(clip.xy / clip.w * grid + 0.5) / grid * clip.w;
        clip.xy = mix(clip.xy, snapped, snapAmount);
    }
    gl_Position = clip;
}
