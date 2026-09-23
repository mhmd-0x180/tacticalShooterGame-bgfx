$input v_color0, v_normal, v_texcoord0, v_view

#include <bgfx_shader.sh>

SAMPLER2D(s_diffuse, 0);

uniform vec4 u_lightDir;
uniform vec4 u_lightColor;

void main()
{
	vec4 texColor = texture2D(s_diffuse, v_texcoord0);
	vec4 albedo = texColor * v_color0;

	// Clean, stable map lighting:
	// Use texture diffuse color directly with subtle directional wrap so geometry details stay visible without pitch black areas
	vec3 N = normalize(v_normal);
	// Soft omni-ambient + gentle directional fill so walls/ground keep their true texture colors
	float wrapDiff = max(0.0, N.y * 0.15 + 0.85); // soft top-down ambient
	vec3 finalColor = albedo.rgb * wrapDiff;

	gl_FragColor = vec4(finalColor, albedo.a);
}
