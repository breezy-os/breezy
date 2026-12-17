#ifndef BZ_SHADERS_H
#define BZ_SHADERS_H
// #################################################################################################

static constexpr char CLIENT_VERT_SRC[] =
"#version 320 es\n"
"layout(location = 0) in highp vec2 a_vertCoord;\n"
"layout(location = 1) in lowp vec2 a_texCoord;\n"

"uniform mat3 u_outputProj;\n"
"uniform mat3 u_surfaceProj;\n"
"uniform mat3 u_surfaceUVProj;\n"

"out lowp vec2 v_texCoord;\n"
"void main() {\n"
"    vec3 p = u_outputProj * u_surfaceProj * vec3(a_vertCoord, 1.0);\n"
"	 gl_Position = vec4(p.xy, 0.0, 1.0);\n"
"	 v_texCoord = (u_surfaceUVProj * vec3(a_texCoord, 1.0)).xy;\n"
"}\n";

static constexpr char CLIENT_FRAG_SRC[] =
"#version 320 es\n"

"in lowp vec2 v_texCoord;\n"

"uniform sampler2D u_texture;\n"
"uniform lowp float u_alpha;\n"
"uniform lowp vec2 u_size;\n"  // Window size
"uniform lowp float u_radius;\n" // Corner radius in px, 0 for square

"out lowp vec4 fragColor;\n"

"lowp float rounded_box_sdf(lowp vec2 point, lowp vec2 half_size, lowp float radius) {\n"
"    lowp vec2 p2 = abs(point) - half_size + radius;\n"
"    return length(max(p2, 0.0)) + min(max(p2.x, p2.y), 0.0) - radius;\n"
"}\n"

"void main() {\n"
	 // Create the rounded-corner mask
"    lowp vec2 point = v_texCoord * u_size - 0.5 * u_size;\n" // Position relative to centerpoint
"    lowp float d = rounded_box_sdf(point, u_size * 0.5, u_radius);\n"
"    lowp float mask = 1.0 - smoothstep(-0.5, 0.5, d);\n"

"	 fragColor = texture(u_texture, v_texCoord) * mask * u_alpha;\n"
"}\n";

// #################################################################################################
#endif
