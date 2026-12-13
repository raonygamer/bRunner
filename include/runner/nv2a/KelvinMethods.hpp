#pragma once

#include <cstdint>

/// Method byte offsets and field definitions for Kelvin, the NV2A 3D class (NV097).
///
/// The XDK Direct3D library writes these offsets into the push buffer. Names follow xemu's `nv2a_regs.h` without
/// the NV097_ prefix.
namespace runner::nv2a::kelvin
{
    /// Size of Kelvin's method address space in bytes.
    constexpr std::uint32_t MethodSpace = 0x2000;

    /// Consumes a method word without changing draw state.
    constexpr std::uint32_t NoOperation = 0x0100;
    /// Waits for the pending flip before rendering continues.
    constexpr std::uint32_t FlipStall = 0x0130;

    /// Surface clip origin x and width in the low and high 16 bits.
    constexpr std::uint32_t SetSurfaceClipHorizontal = 0x0200;
    /// Surface clip origin y and height in the low and high 16 bits.
    constexpr std::uint32_t SetSurfaceClipVertical = 0x0204;
    /// Color and depth formats and surface layout.
    constexpr std::uint32_t SetSurfaceFormat = 0x0208;
    /// Row pitches in bytes, color in the low half and zeta in the high half.
    constexpr std::uint32_t SetSurfacePitch = 0x020C;
    /// Color surface offset in its DMA context.
    constexpr std::uint32_t SetSurfaceColorOffset = 0x0210;
    /// Depth and stencil surface offset in its DMA context.
    constexpr std::uint32_t SetSurfaceZetaOffset = 0x0214;

    /// Control word for stencil writes, depth representation and color space conversion.
    constexpr std::uint32_t SetControl0 = 0x0290;
    /// Bit 0 allowing stencil writes.
    constexpr std::uint32_t Control0StencilWrite = 0x00000001;
    /// Bit 12 selecting floating-point depth.
    constexpr std::uint32_t Control0FloatDepth = 0x00001000;
    /// Bit 16 selecting W buffering.
    constexpr std::uint32_t Control0WBuffer = 0x00010000;
    /// Bit 20 enabling perspective-correct depth.
    constexpr std::uint32_t Control0PerspectiveDepth = 0x00100000;
    /// Conversion flag at the start of the color space field in bits 28 through 31.
    constexpr std::uint32_t Control0ColorSpaceConvert = 0x10000000;

    /// First register combiner's alpha input selectors and mappings.
    constexpr std::uint32_t SetCombinerAlphaInput = 0x0260;
    /// First word of final combiner inputs for specular and fog.
    constexpr std::uint32_t SetCombinerSpecularFogCW0 = 0x0288;
    /// Remaining final combiner inputs and control flags.
    constexpr std::uint32_t SetCombinerSpecularFogCW1 = 0x028C;
    /// First stage's constant color for combiner factor zero.
    constexpr std::uint32_t SetCombinerFactor0 = 0x0A60;
    /// First stage's constant color for combiner factor one.
    constexpr std::uint32_t SetCombinerFactor1 = 0x0A80;
    /// First combiner's alpha output routing and modifiers.
    constexpr std::uint32_t SetCombinerAlphaOutput = 0x0AA0;
    /// First combiner's color input selectors and mappings.
    constexpr std::uint32_t SetCombinerColorInput = 0x0AC0;
    /// First of the two constant colors used by the final combiner.
    constexpr std::uint32_t SetSpecularFogFactor = 0x1E20;
    /// First combiner's color output routing and modifiers.
    constexpr std::uint32_t SetCombinerColorOutput = 0x1E40;
    /// Active combiner count and stage control flags.
    constexpr std::uint32_t SetCombinerControl = 0x1E60;
    /// Packed texture shader operation for each stage.
    constexpr std::uint32_t SetShaderStageProgram = 0x1E70;
    /// RGB input mapping used by texture shader dot products.
    constexpr std::uint32_t SetDotRGBMapping = 0x1E74;
    /// Source stage selection for dependent texture operations.
    constexpr std::uint32_t SetShaderOtherStageInput = 0x1E78;
    /// Comparison direction for each texture shader clip plane.
    constexpr std::uint32_t SetShaderClipPlaneMode = 0x17F8;

    /// Fog falloff function applied to the generated coordinate.
    constexpr std::uint32_t SetFogMode = 0x029C;
    /// Source of the fixed-function fog coordinate.
    constexpr std::uint32_t SetFogGenMode = 0x02A0;
    /// Enables vertex fog computation.
    constexpr std::uint32_t SetFogEnable = 0x02A4;
    /// Packed fog color with red in the least significant byte.
    constexpr std::uint32_t SetFogColor = 0x02A8;
    /// Three floating-point fog parameters, bias and scale followed by an unused value.
    constexpr std::uint32_t SetFogParams = 0x09C0;
    /// First component of the fog plane shared with transform constants.
    constexpr std::uint32_t SetFogPlane = 0x09D0;

    /// Enables fragment rejection by alpha comparison.
    constexpr std::uint32_t SetAlphaTestEnable = 0x0300;
    /// Enables blending with the destination color.
    constexpr std::uint32_t SetBlendEnable = 0x0304;
    /// Enables rejection of selected polygon faces.
    constexpr std::uint32_t SetCullFaceEnable = 0x0308;
    /// Enables fragment depth comparison.
    constexpr std::uint32_t SetDepthTestEnable = 0x030C;
    /// Enables fixed-function vertex lighting.
    constexpr std::uint32_t SetLightingEnable = 0x0314;
    /// Enables stencil testing.
    constexpr std::uint32_t SetStencilTestEnable = 0x032C;
    /// Enables depth bias for filled polygons.
    constexpr std::uint32_t SetPolyOffsetFillEnable = 0x0338;
    /// Comparison function for the alpha test.
    constexpr std::uint32_t SetAlphaFunc = 0x033C;
    /// Alpha reference value in the low byte.
    constexpr std::uint32_t SetAlphaRef = 0x0340;
    /// Source contribution multiplier for blending.
    constexpr std::uint32_t SetBlendFuncSFactor = 0x0344;
    /// Destination contribution multiplier for blending.
    constexpr std::uint32_t SetBlendFuncDFactor = 0x0348;
    /// Constant color selected by constant blend factors.
    constexpr std::uint32_t SetBlendColor = 0x034C;
    /// Operation combining the scaled source and destination.
    constexpr std::uint32_t SetBlendEquation = 0x0350;
    /// Comparison of incoming and stored depth.
    constexpr std::uint32_t SetDepthFunc = 0x0354;
    /// Write enables for individual color channels.
    constexpr std::uint32_t SetColorMask = 0x0358;
    /// Allows fragment depth writes.
    constexpr std::uint32_t SetDepthMask = 0x035C;
    /// Stencil bits that operations may change.
    constexpr std::uint32_t SetStencilMask = 0x0360;
    /// Comparison function for stencil testing.
    constexpr std::uint32_t SetStencilFunc = 0x0364;
    /// Reference value for stencil tests and replacement.
    constexpr std::uint32_t SetStencilFuncRef = 0x0368;
    /// Stencil bits used by the comparison.
    constexpr std::uint32_t SetStencilFuncMask = 0x036C;
    /// Stencil operation when the stencil comparison fails.
    constexpr std::uint32_t SetStencilOpFail = 0x0370;
    /// Stencil operation when stencil passes but depth fails.
    constexpr std::uint32_t SetStencilOpZFail = 0x0374;
    /// Stencil operation when both comparisons pass.
    constexpr std::uint32_t SetStencilOpZPass = 0x0378;
    /// Selects flat shading or interpolation across the primitive.
    constexpr std::uint32_t SetShadeMode = 0x037C;
    /// Depth bias proportional to polygon slope.
    constexpr std::uint32_t SetPolygonOffsetScaleFactor = 0x0384;
    /// Constant polygon depth offset.
    constexpr std::uint32_t SetPolygonOffsetBias = 0x0388;
    /// Lower depth clipping bound.
    constexpr std::uint32_t SetClipMin = 0x0394;
    /// Upper depth clipping bound.
    constexpr std::uint32_t SetClipMax = 0x0398;
    /// Polygon orientation selected for culling.
    constexpr std::uint32_t SetCullFace = 0x039C;
    /// Winding order interpreted as front-facing.
    constexpr std::uint32_t SetFrontFace = 0x03A0;
    /// Enables separate lighting for back faces.
    constexpr std::uint32_t SetTwoSideLightEnable = 0x17C4;

    /// First per-stage enable for fixed-function texture matrices.
    constexpr std::uint32_t SetTextureMatrixEnable = 0x0420;
    /// Start of the projection matrix, 16 floats in row-major order.
    constexpr std::uint32_t SetProjectionMatrix = 0x0440;
    /// First of four row-major model-view matrices, 16 floats each.
    constexpr std::uint32_t SetModelViewMatrix = 0x0480;
    /// First of the four inverse model-view matrices following the model-view bank.
    constexpr std::uint32_t SetInverseModelViewMatrix = 0x0580;
    /// Start of the combined transform matrix, 16 floats in row-major order.
    constexpr std::uint32_t SetCompositeMatrix = 0x0680;
    /// First texture coordinate matrix, one row-major matrix of 16 floats per stage.
    constexpr std::uint32_t SetTextureMatrix = 0x06C0;
    /// First component of the post-transform viewport translation.
    constexpr std::uint32_t SetViewportOffset = 0x0A20;
    /// First component of the post-transform viewport scale.
    constexpr std::uint32_t SetViewportScale = 0x0AF0;

    /// Uploads vertex instructions, advancing the destination after each group of four words.
    constexpr std::uint32_t SetTransformProgram = 0x0B00;
    /// Number of method words available for a consecutive program upload.
    constexpr std::uint32_t SetTransformProgramWords = 32;
    /// Uploads transform constants, advancing the destination after four components.
    constexpr std::uint32_t SetTransformConstant = 0x0B80;
    /// Number of method words available for a consecutive constant upload.
    constexpr std::uint32_t SetTransformConstantWords = 32;
    /// Bits zero and one select a vertex program for value two and fixed-function processing otherwise.
    constexpr std::uint32_t SetTransformExecutionMode = 0x1E94;
    /// Slot receiving the next vertex program instruction.
    constexpr std::uint32_t SetTransformProgramLoad = 0x1E9C;
    /// Entry slot for vertex program execution.
    constexpr std::uint32_t SetTransformProgramStart = 0x1EA0;
    /// Register receiving the next transform constant.
    constexpr std::uint32_t SetTransformConstantLoad = 0x1EA4;

    /// Immediate position in three floats, completed with a homogeneous component of one.
    constexpr std::uint32_t SetVertex3F = 0x1500;
    /// Immediate position in four floats, emitted on the fourth component.
    constexpr std::uint32_t SetVertex4F = 0x1518;
    /// Packed diffuse D3DCOLOR with blue in the low byte.
    constexpr std::uint32_t SetDiffuseColor4UB = 0x156C;
    /// First attribute in the two-float bank, completed with zero and one.
    constexpr std::uint32_t SetVertexData2F = 0x1880;
    /// Two signed short components per attribute packed into one word.
    constexpr std::uint32_t SetVertexData2S = 0x1900;
    /// Four normalized unsigned byte components per attribute in one word.
    constexpr std::uint32_t SetVertexData4UB = 0x1940;
    /// Four signed short components per attribute in two words.
    constexpr std::uint32_t SetVertexData4S = 0x1980;
    /// Four floating-point components per attribute in four words.
    constexpr std::uint32_t SetVertexData4F = 0x1A00;

    /// First vertex array offset with bit 31 selecting the DMA context.
    constexpr std::uint32_t SetVertexDataArrayOffset = 0x1720;
    /// First array format with type in bits 0 to 3, component count in 4 to 7 and byte stride from bit 8. Zero
    /// components disable the array.
    constexpr std::uint32_t SetVertexDataArrayFormat = 0x1760;

    /// Begins a primitive with a type from one (points) to ten (polygon), or ends it with zero.
    constexpr std::uint32_t SetBeginEnd = 0x17FC;
    /// Packed pair of 16-bit vertex indices, first in the low half.
    constexpr std::uint32_t ArrayElement16 = 0x1800;
    /// One full 32-bit vertex index per word.
    constexpr std::uint32_t ArrayElement32 = 0x1808;
    /// First vertex in bits 0 to 23 and count minus one in bits 24 to 31.
    constexpr std::uint32_t DrawArrays = 0x1810;
    /// Complete vertex data with enabled attributes packed in order.
    constexpr std::uint32_t InlineArray = 0x1818;

    /// Depth clear value, with stencil in the low byte for 24-bit depth.
    constexpr std::uint32_t SetZStencilClearValue = 0x1D8C;
    /// Packed color used for the next clear.
    constexpr std::uint32_t SetColorClearValue = 0x1D90;
    /// Starts a clear with depth selected by bit 0, stencil by bit 1 and color channels by bits 4 to 7.
    constexpr std::uint32_t ClearSurface = 0x1D94;
    /// Inclusive left and right bounds in the low and high 16 bits.
    constexpr std::uint32_t SetClearRectHorizontal = 0x1D98;
    /// Inclusive top and bottom bounds in the low and high 16 bits.
    constexpr std::uint32_t SetClearRectVertical = 0x1D9C;

    /// Base texel offset for the first texture stage.
    constexpr std::uint32_t SetTextureOffset = 0x1B00;
    /// Texture dimensionality, color encoding, level count and power-of-two dimensions.
    constexpr std::uint32_t SetTextureFormat = 0x1B04;
    /// Address modes for the three texture coordinates.
    constexpr std::uint32_t SetTextureAddress = 0x1B08;
    /// Stage control flags including the texture enable at bit 30.
    constexpr std::uint32_t SetTextureControl0 = 0x1B0C;
    /// Linear texture row pitch in the high half-word.
    constexpr std::uint32_t SetTextureControl1 = 0x1B10;
    /// Minification, magnification and mipmap filters with signed level bias.
    constexpr std::uint32_t SetTextureFilter = 0x1B14;
    /// Linear texture width in the high half and height in the low half.
    constexpr std::uint32_t SetTextureImageRect = 0x1B1C;
    /// Palette location and size for indexed texels.
    constexpr std::uint32_t SetTexturePalette = 0x1B20;
    /// Color returned by border addressing outside the image.
    constexpr std::uint32_t SetTextureBorderColor = 0x1B24;
    /// First of four floats mapping bump samples to coordinate displacements.
    constexpr std::uint32_t SetTextureBumpEnvMatrix = 0x1B28;
    /// Scale applied to bump environment luminance.
    constexpr std::uint32_t SetTextureBumpEnvScale = 0x1B38;
    /// Offset added to scaled bump environment luminance.
    constexpr std::uint32_t SetTextureBumpEnvOffset = 0x1B3C;
    /// Byte distance between corresponding methods of adjacent texture stages.
    constexpr std::uint32_t TextureStride = 0x40;

    /// Capacity of the vertex program store in instructions.
    constexpr std::uint32_t ProgramSlots = 136;
    /// Number of four-component transform constant registers.
    constexpr std::uint32_t ConstantRegisters = 192;
    /// Number of vertex attribute slots.
    constexpr std::uint32_t Attributes = 16;

    /// First composite matrix register in xemu's `NV_IGRAPH_XF_XFCTX_*` layout.
    constexpr std::uint32_t CompositeMatrixRow = 0x00;
    /// First projection matrix register.
    constexpr std::uint32_t ProjectionMatrixRow = 0x04;
    /// First model-view matrix register, with eight rows between matrices.
    constexpr std::uint32_t ModelViewMatrixRow = 0x08;
    /// First inverse model-view matrix register, four rows after its forward matrix.
    constexpr std::uint32_t InverseModelViewMatrixRow = 0x0C;
    /// Constant register shared with the fog plane.
    constexpr std::uint32_t FogPlaneRow = 0x39;
    /// Constant register shared with viewport scale.
    constexpr std::uint32_t ViewportScaleRow = 0x3A;
    /// Constant register shared with viewport translation.
    constexpr std::uint32_t ViewportOffsetRow = 0x3B;
    /// First texture matrix register, with eight rows between stages.
    constexpr std::uint32_t TextureMatrixRow = 0x44;

    /// Inline attribute whose completion emits a vertex.
    constexpr std::uint32_t PositionAttribute = 0;
    /// Attribute holding the fixed-function diffuse color.
    constexpr std::uint32_t DiffuseAttribute = 3;
}
