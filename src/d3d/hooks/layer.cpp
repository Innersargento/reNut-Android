#include "d3d/hooks/layer.h"
#include "platform/log.h"
#include "platform/settings.h"
#include "d3d/frontend/native_d3d.h"
#include "guest/guest_address.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include <format>
#include <rex/memory.h>
#include <rex/ppc/recompiled_code.h>
#include "platform/guest.h"
#include <rex/ppc/hook.h>





namespace renut::d3d::port {
bool Handle_D3D_FitScalerParameters(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_StartTilingLists(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_SwapNotify(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_NotifyPresented(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_GetSubresourceLayout(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_ResetDeviceRegisters(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_InitializeApiState(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_EmitSurfaceState(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_EmitRegisterWords(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_EmitConstantVectors(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_EmitClipPlanes(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_EmitConstantBlocks(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_FrontBufferFormatPacket(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_ResetAllState(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_SetupTileExtent(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_ExportBegin(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_ExportEnd(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_MarkEdramBits(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_EndTilingLists(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetGammaRamp(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetPWLGamma(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_BlockUntilIdle(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_AddRef(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_Release(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetDeviceCaps(PPCContext& ctx, uint8_t* base);
bool Handle_D3DResource_GetDevice(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_DrawVerticesUP(PPCContext& ctx, uint8_t* base);
bool Handle_D3DVertexShader_Bind(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetVertexShader(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetPixelShader(PPCContext& ctx, uint8_t* base);
bool Handle_XGRegisterVertexShader(PPCContext& ctx, uint8_t* base);
bool Handle_XGRegisterPixelShader(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_CreateVertexShader(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_CreatePixelShader(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_CreateVertexDeclaration(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetVertexShaderConstantFN(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetPixelShaderConstantFN(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_IsFencePending(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_CDevice_BlockOnFence(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_BlockOnFence(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_CreateVertexBuffer(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_CreateIndexBuffer(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_CreateTexture(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_CreateSurface(PPCContext& ctx, uint8_t* base);
bool Handle_D3DVertexBuffer_Lock(PPCContext& ctx, uint8_t* base);
bool Handle_D3DIndexBuffer_Lock(PPCContext& ctx, uint8_t* base);
bool Handle_D3DArrayTexture_LockRect(PPCContext& ctx, uint8_t* base);
bool Handle_D3DLineTexture_LockRect(PPCContext& ctx, uint8_t* base);
bool Handle_D3DSurface_LockRect(PPCContext& ctx, uint8_t* base);
bool Handle_D3DVolume_LockBox(PPCContext& ctx, uint8_t* base);
bool Handle_D3DVertexBuffer_Unlock(PPCContext& ctx, uint8_t* base);
bool Handle_D3DSurface_UnlockRect(PPCContext& ctx, uint8_t* base);
bool Handle_D3DArrayTexture_UnlockRect(PPCContext& ctx, uint8_t* base);
bool Handle_D3DConstantBuffer_Unlock(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_DestroyResource(PPCContext& ctx, uint8_t* base);
bool Handle_D3DSurface_GetDesc(PPCContext& ctx, uint8_t* base);
bool Handle_D3DVolume_GetDesc(PPCContext& ctx, uint8_t* base);
bool Handle_D3DTexture_GetSurfaceLevel(PPCContext& ctx, uint8_t* base);
bool Handle_D3DCubeTexture_GetCubeMapSurface(PPCContext& ctx, uint8_t* base);
bool Handle_D3DVolumeTexture_GetVolumeLevel(PPCContext& ctx, uint8_t* base);
bool Handle_D3DResource_AddRef(PPCContext& ctx, uint8_t* base);
bool Handle_D3DResource_Release(PPCContext& ctx, uint8_t* base);
bool Handle_D3DResource_GetType(PPCContext& ctx, uint8_t* base);
bool Handle_D3DBaseTexture_GetLevelCount(PPCContext& ctx, uint8_t* base);
bool Handle_D3DArrayTexture_GetArraySize(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderTarget(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetDepthStencilSurface(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetStreamSource(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetViewport(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetVertexFetchConstant(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_EndIndexedVertices(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetDisplayMode(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_ZEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_ZFunc(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_ZWriteEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_FillMode(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_CullMode(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_AlphaBlendEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_SeparateAlphaBlendEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_BlendFactor(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_SrcBlend(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_DestBlend(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_BlendOp(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_SrcBlendAlpha(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_DestBlendAlpha(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_BlendOpAlpha(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_AlphaTestEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_AlphaRef(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_AlphaFunc(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_StencilEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_TwoSidedStencilMode(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_StencilFail(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_StencilZFail(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_StencilPass(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_StencilFunc(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_StencilRef(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_StencilMask(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_StencilWriteMask(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_CCWStencilFail(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_CCWStencilZFail(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_CCWStencilPass(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_CCWStencilFunc(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_CCWStencilRef(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_CCWStencilMask(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_CCWStencilWriteMask(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_ClipPlaneEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_PointSize(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_PointSizeMin(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_PointSpriteEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_PointSizeMax(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_MultiSampleAntiAlias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_MultiSampleMask(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_ScissorTestEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_SlopeScaleDepthBias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_DepthBias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_ColorWriteEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_ColorWriteEnable1(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_ColorWriteEnable2(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_ColorWriteEnable3(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_TessellationMode(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_MinTessellationLevel(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_MaxTessellationLevel(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap0(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap1(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap2(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap3(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap4(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap5(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap6(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap7(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap8(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap9(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap10(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap11(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap12(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap13(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap14(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Wrap15(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_ViewportEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_HighPrecisionBlendEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_HighPrecisionBlendEnable1(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_HighPrecisionBlendEnable2(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_HighPrecisionBlendEnable3(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_HalfPixelOffset(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_PrimitiveResetEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_PrimitiveResetIndex(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_AlphaToMaskEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_AlphaToMaskOffsets(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_GuardBand_X(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_GuardBand_Y(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_DiscardBand_X(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_DiscardBand_Y(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_HiStencilEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_HiStencilWriteEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_HiStencilFunc(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_HiStencilRef(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_PresentInterval(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_PresentImmediateThreshold(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_HiZEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_HiZWriteEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_LastPixel(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_LineWidth(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderState_Buffer2Frames(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_AddressU(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_AddressV(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_AddressW(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_BorderColor(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_MagFilter(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_MinFilter(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_MipFilter(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_MipMapLodBias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_MaxMipLevel(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_MaxAnisotropy(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_MagFilterZ(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_MinFilterZ(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_SeparateZFilterEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_MinMipLevel(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_TrilinearThreshold(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_AnisotropyBias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_HGradientExpBias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_VGradientExpBias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_WhiteBorderColorW(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetSamplerState_PointBorderEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetClipPlane(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetVertexShaderConstantB(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetPixelShaderConstantB(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetVertexShaderConstantI(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetPixelShaderConstantI(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetTexture(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetTexture_Inline(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetStreamSource(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetIndices(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetVertexDeclaration(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetViewport(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_SetViewport(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetScissorRect(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetRenderTarget(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetDepthStencilSurface(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetPredication(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetCommandBufferPredication(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetShaderGPRAllocation(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetScreenExtentQueryMode(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_FlushHiZStencil(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_UnsetAll(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_BeginCommandBuffer(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_EndCommandBuffer(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_RunCommandBuffer(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_Clear(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_ClearF(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_Present(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_SetScalerParameters(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_InsertCallback(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_DrawIndexedVerticesUP(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_BeginExport(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_EndExport(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_InitializeHardwareDevice(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_Swap(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_BeginTiling(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_EndTiling(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_AllocateEdramMemory(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_ZEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_ZFunc(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_ZWriteEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_FillMode(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_CullMode(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_AlphaBlendEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_SeparateAlphaBlendEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_BlendFactor(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_SrcBlend(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_DestBlend(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_BlendOp(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_SrcBlendAlpha(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_DestBlendAlpha(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_BlendOpAlpha(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_AlphaTestEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_AlphaRef(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_AlphaFunc(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_StencilEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_TwoSidedStencilMode(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_StencilFail(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_StencilZFail(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_StencilPass(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_StencilFunc(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_StencilRef(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_StencilMask(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_StencilWriteMask(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_CCWStencilFail(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_CCWStencilZFail(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_CCWStencilPass(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_CCWStencilFunc(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_CCWStencilRef(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_CCWStencilMask(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_CCWStencilWriteMask(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_ClipPlaneEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_PointSize(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_PointSizeMin(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_PointSpriteEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_PointSizeMax(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_MultiSampleAntiAlias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_MultiSampleMask(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_ScissorTestEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_SlopeScaleDepthBias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_DepthBias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_ColorWriteEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_ColorWriteEnable1(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_ColorWriteEnable2(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_ColorWriteEnable3(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_TessellationMode(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_MinTessellationLevel(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_MaxTessellationLevel(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap0(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap1(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap2(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap3(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap4(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap5(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap6(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap7(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap8(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap9(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap10(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap11(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap12(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap13(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap14(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Wrap15(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_ViewportEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_HighPrecisionBlendEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_HighPrecisionBlendEnable1(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_HighPrecisionBlendEnable2(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_HighPrecisionBlendEnable3(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_HalfPixelOffset(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_PrimitiveResetEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_PrimitiveResetIndex(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_AlphaToMaskEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_AlphaToMaskOffsets(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_GuardBand_X(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_GuardBand_Y(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_DiscardBand_X(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_DiscardBand_Y(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_HiStencilEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_HiStencilWriteEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_HiStencilFunc(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_HiStencilRef(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_PresentInterval(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_PresentImmediateThreshold(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_HiZEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_HiZWriteEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_LastPixel(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_LineWidth(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetRenderState_Buffer2Frames(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_AddressU(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_AddressV(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_AddressW(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_BorderColor(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_MagFilter(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_MinFilter(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_MipFilter(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_MipMapLodBias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_MaxMipLevel(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_MaxAnisotropy(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_MagFilterZ(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_MinFilterZ(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_SeparateZFilterEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_MinMipLevel(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_TrilinearThreshold(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_AnisotropyBias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_HGradientExpBias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_VGradientExpBias(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_WhiteBorderColorW(PPCContext& ctx, uint8_t* base);
bool Handle_D3DDevice_GetSamplerState_PointBorderEnable(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_UnlockResource(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_Get2DSurfaceDesc(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_Get3DSurfaceDesc(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_BlockSizeOfGpuFormat(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_GetMaxMipLevels(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_GetTextureDimensions(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_AlignTextureDimensions(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_GetMipTailLevelOffsetCoords(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_FindTextureSize(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_SetTextureHeader(PPCContext& ctx, uint8_t* base);
bool Handle_D3D_InitializePresentationParameters(PPCContext& ctx, uint8_t* base);
bool Handle_Visibility_UpdateObjectViews(PPCContext& ctx, uint8_t* base);
bool Handle_Visibility_TestQueueEntry(PPCContext& ctx, uint8_t* base);
bool Handle_Visibility_QueuePart(PPCContext& ctx, uint8_t* base);
}  // namespace renut::d3d::port

namespace renut::d3d {
namespace {

constexpr const char* kNames[] = {
#define X(name) #name,
#include "d3d/hooks/functions.h"
#undef X
};

std::array<std::atomic<uint64_t>, kFunctionCount> counts;
// renut_d3d_report_swaps, read once: every intercepted call tests it.
std::atomic<int32_t> report_every{-1};

inline int32_t ReportEvery() {
  int32_t every = report_every.load(std::memory_order_relaxed);
  if (every < 0) {
    every = std::max(0, renut::GetSettings().d3d_report_swaps.Get());
    report_every.store(every, std::memory_order_relaxed);
  }
  return every;
}

std::mutex dump_mutex;
std::string dump_directory;
std::unordered_set<uint64_t> dumped;

uint32_t LoadBE32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

bool IsContainer(const uint8_t* data) {
  return (LoadBE32(data) & 0xFFFFFF00) == 0x102A1100 && LoadBE32(data + 28) == 0 &&
         LoadBE32(data + 32) == 0;
}

// Saves a complete shader container - the virtual part the object was built
// from, followed by the physical part (literals and microcode) the GPU reads -
// once the object is registered, so the microcode is byte for byte what the
// GPU backend is handed (XGRegisterVertexShader patches it).
//
// Object layout, from the recompiled XGRegisterVertexShader/PixelShader and
// XGGetMicrocodeShaderParts: a vertex shader object is 872 bytes, a pixel
// shader object 40, and the container's virtual part follows the object. The
// physical part's guest address is stored at +32 (vertex) or +24 (pixel).
void DumpShaderObject(uint8_t* base, uint32_t object, bool vertex) {
  if (!object) {
    return;
  }
  uint32_t container = 0;
  for (uint32_t offset : {vertex ? 872u : 40u, vertex ? 40u : 872u}) {
    if (IsContainer(renut::GuestPtr(base, object + offset))) {
      container = object + offset;
      break;
    }
  }
  if (!container) {
    static std::atomic<int> warned{0};
    if (warned.fetch_add(1) < 8) {
      REXLOG_CAT_WARN(rex::log::renut, "Renut: shader object {:08X} has no container after it", object);
    }
    return;
  }
  const uint8_t* header = renut::GuestPtr(base, container);
  uint32_t virtual_size = LoadBE32(header + 4);
  uint32_t physical_size = LoadBE32(header + 8);
  uint32_t physical = LoadBE32(renut::GuestPtr(base, object + (vertex ? 32 : 24)));
  if (!physical || virtual_size < 36 || virtual_size > (1u << 20) || physical_size > (1u << 20)) {
    return;
  }
  const uint8_t* body = renut::GuestPtr(base, physical);
  {
    std::lock_guard lock(dump_mutex);
    if (dump_directory.empty()) {
      return;
    }
  }
  // FNV-1a: stable across runs, good enough to deduplicate files. Hashed where the bytes are: the blob
  // is only built for a shader not dumped yet.
  uint64_t hash = 0xCBF29CE484222325ull;
  for (uint32_t i = 0; i < virtual_size; ++i) {
    hash = (hash ^ header[i]) * 0x100000001B3ull;
  }
  for (uint32_t i = 0; i < physical_size; ++i) {
    hash = (hash ^ body[i]) * 0x100000001B3ull;
  }
  std::lock_guard lock(dump_mutex);
  if (dump_directory.empty() || !dumped.insert(hash).second) {
    return;
  }
  auto path = std::format("{}/{}_{:016X}.bin", dump_directory, vertex ? "vs" : "ps", hash);
  if (FILE* file = std::fopen(path.c_str(), "wb")) {
    std::fwrite(header, 1, virtual_size, file);
    std::fwrite(body, 1, physical_size, file);
    std::fclose(file);
  }
}

void Report() {
  std::vector<std::pair<uint64_t, uint32_t>> sorted;
  uint64_t total = 0;
  for (uint32_t i = 0; i < kFunctionCount; ++i) {
    uint64_t n = counts[i].exchange(0, std::memory_order_relaxed);
    total += n;
    if (n) {
      sorted.emplace_back(n, i);
    }
  }
  std::sort(sorted.rbegin(), sorted.rend());
  std::string line = std::format("Renut: D3D calls ({} total, {} functions):", total, sorted.size());
  for (size_t i = 0; i < std::min<size_t>(sorted.size(), 40); ++i) {
    line += std::format(" {}={}", kNames[sorted[i].second], sorted[i].first);
  }
  REXLOG_CAT_INFO(rex::log::renut, "{}", line);
}

[[gnu::always_inline]] inline bool DispatchDirect(Function function, PPCContext& ctx, uint8_t* base) {
  switch (function) {
    case kD3D_FitScalerParameters: return renut::d3d::port::Handle_D3D_FitScalerParameters(ctx, base);
    case kD3D_StartTilingLists: return renut::d3d::port::Handle_D3D_StartTilingLists(ctx, base);
    case kD3D_SwapNotify: return renut::d3d::port::Handle_D3D_SwapNotify(ctx, base);
    case kD3D_NotifyPresented: return renut::d3d::port::Handle_D3D_NotifyPresented(ctx, base);
    case kD3D_GetSubresourceLayout: return renut::d3d::port::Handle_D3D_GetSubresourceLayout(ctx, base);
    case kD3D_ResetDeviceRegisters: return renut::d3d::port::Handle_D3D_ResetDeviceRegisters(ctx, base);
    case kD3D_InitializeApiState: return renut::d3d::port::Handle_D3D_InitializeApiState(ctx, base);
    case kD3D_EmitSurfaceState: return renut::d3d::port::Handle_D3D_EmitSurfaceState(ctx, base);
    case kD3D_EmitRegisterWords: return renut::d3d::port::Handle_D3D_EmitRegisterWords(ctx, base);
    case kD3D_EmitConstantVectors: return renut::d3d::port::Handle_D3D_EmitConstantVectors(ctx, base);
    case kD3D_EmitClipPlanes: return renut::d3d::port::Handle_D3D_EmitClipPlanes(ctx, base);
    case kD3D_EmitConstantBlocks: return renut::d3d::port::Handle_D3D_EmitConstantBlocks(ctx, base);
    case kD3D_FrontBufferFormatPacket: return renut::d3d::port::Handle_D3D_FrontBufferFormatPacket(ctx, base);
    case kD3D_ResetAllState: return renut::d3d::port::Handle_D3D_ResetAllState(ctx, base);
    case kD3D_SetupTileExtent: return renut::d3d::port::Handle_D3D_SetupTileExtent(ctx, base);
    case kD3D_ExportBegin: return renut::d3d::port::Handle_D3D_ExportBegin(ctx, base);
    case kD3D_ExportEnd: return renut::d3d::port::Handle_D3D_ExportEnd(ctx, base);
    case kD3D_MarkEdramBits: return renut::d3d::port::Handle_D3D_MarkEdramBits(ctx, base);
    case kD3D_EndTilingLists: return renut::d3d::port::Handle_D3D_EndTilingLists(ctx, base);
    case kD3DDevice_SetGammaRamp: return renut::d3d::port::Handle_D3DDevice_SetGammaRamp(ctx, base);
    case kD3DDevice_SetPWLGamma: return renut::d3d::port::Handle_D3DDevice_SetPWLGamma(ctx, base);
    case kD3DDevice_BlockUntilIdle: return renut::d3d::port::Handle_D3DDevice_BlockUntilIdle(ctx, base);
    case kD3DDevice_AddRef: return renut::d3d::port::Handle_D3DDevice_AddRef(ctx, base);
    case kD3DDevice_Release: return renut::d3d::port::Handle_D3DDevice_Release(ctx, base);
    case kD3DDevice_GetDeviceCaps: return renut::d3d::port::Handle_D3DDevice_GetDeviceCaps(ctx, base);
    case kD3DResource_GetDevice: return renut::d3d::port::Handle_D3DResource_GetDevice(ctx, base);
    case kD3DDevice_DrawVerticesUP: return renut::d3d::port::Handle_D3DDevice_DrawVerticesUP(ctx, base);
    case kD3DVertexShader_Bind: return renut::d3d::port::Handle_D3DVertexShader_Bind(ctx, base);
    case kD3DDevice_SetVertexShader: return renut::d3d::port::Handle_D3DDevice_SetVertexShader(ctx, base);
    case kD3DDevice_SetPixelShader: return renut::d3d::port::Handle_D3DDevice_SetPixelShader(ctx, base);
    case kXGRegisterVertexShader: return renut::d3d::port::Handle_XGRegisterVertexShader(ctx, base);
    case kXGRegisterPixelShader: return renut::d3d::port::Handle_XGRegisterPixelShader(ctx, base);
    case kD3DDevice_CreateVertexShader: return renut::d3d::port::Handle_D3DDevice_CreateVertexShader(ctx, base);
    case kD3DDevice_CreatePixelShader: return renut::d3d::port::Handle_D3DDevice_CreatePixelShader(ctx, base);
    case kD3DDevice_CreateVertexDeclaration: return renut::d3d::port::Handle_D3DDevice_CreateVertexDeclaration(ctx, base);
    case kD3DDevice_SetVertexShaderConstantFN: return renut::d3d::port::Handle_D3DDevice_SetVertexShaderConstantFN(ctx, base);
    case kD3DDevice_SetPixelShaderConstantFN: return renut::d3d::port::Handle_D3DDevice_SetPixelShaderConstantFN(ctx, base);
    case kD3DDevice_IsFencePending: return renut::d3d::port::Handle_D3DDevice_IsFencePending(ctx, base);
    case kD3D_CDevice_BlockOnFence: return renut::d3d::port::Handle_D3D_CDevice_BlockOnFence(ctx, base);
    case kD3DDevice_BlockOnFence: return renut::d3d::port::Handle_D3DDevice_BlockOnFence(ctx, base);
    case kD3DDevice_CreateVertexBuffer: return renut::d3d::port::Handle_D3DDevice_CreateVertexBuffer(ctx, base);
    case kD3DDevice_CreateIndexBuffer: return renut::d3d::port::Handle_D3DDevice_CreateIndexBuffer(ctx, base);
    case kD3DDevice_CreateTexture: return renut::d3d::port::Handle_D3DDevice_CreateTexture(ctx, base);
    case kD3DDevice_CreateSurface: return renut::d3d::port::Handle_D3DDevice_CreateSurface(ctx, base);
    case kD3DVertexBuffer_Lock: return renut::d3d::port::Handle_D3DVertexBuffer_Lock(ctx, base);
    case kD3DIndexBuffer_Lock: return renut::d3d::port::Handle_D3DIndexBuffer_Lock(ctx, base);
    case kD3DArrayTexture_LockRect: return renut::d3d::port::Handle_D3DArrayTexture_LockRect(ctx, base);
    case kD3DLineTexture_LockRect: return renut::d3d::port::Handle_D3DLineTexture_LockRect(ctx, base);
    case kD3DSurface_LockRect: return renut::d3d::port::Handle_D3DSurface_LockRect(ctx, base);
    case kD3DVolume_LockBox: return renut::d3d::port::Handle_D3DVolume_LockBox(ctx, base);
    case kD3DVertexBuffer_Unlock: return renut::d3d::port::Handle_D3DVertexBuffer_Unlock(ctx, base);
    case kD3DSurface_UnlockRect: return renut::d3d::port::Handle_D3DSurface_UnlockRect(ctx, base);
    case kD3DArrayTexture_UnlockRect: return renut::d3d::port::Handle_D3DArrayTexture_UnlockRect(ctx, base);
    case kD3DConstantBuffer_Unlock: return renut::d3d::port::Handle_D3DConstantBuffer_Unlock(ctx, base);
    case kD3D_DestroyResource: return renut::d3d::port::Handle_D3D_DestroyResource(ctx, base);
    case kD3DSurface_GetDesc: return renut::d3d::port::Handle_D3DSurface_GetDesc(ctx, base);
    case kD3DVolume_GetDesc: return renut::d3d::port::Handle_D3DVolume_GetDesc(ctx, base);
    case kD3DTexture_GetSurfaceLevel: return renut::d3d::port::Handle_D3DTexture_GetSurfaceLevel(ctx, base);
    case kD3DCubeTexture_GetCubeMapSurface: return renut::d3d::port::Handle_D3DCubeTexture_GetCubeMapSurface(ctx, base);
    case kD3DVolumeTexture_GetVolumeLevel: return renut::d3d::port::Handle_D3DVolumeTexture_GetVolumeLevel(ctx, base);
    case kD3DResource_AddRef: return renut::d3d::port::Handle_D3DResource_AddRef(ctx, base);
    case kD3DResource_Release: return renut::d3d::port::Handle_D3DResource_Release(ctx, base);
    case kD3DResource_GetType: return renut::d3d::port::Handle_D3DResource_GetType(ctx, base);
    case kD3DBaseTexture_GetLevelCount: return renut::d3d::port::Handle_D3DBaseTexture_GetLevelCount(ctx, base);
    case kD3DArrayTexture_GetArraySize: return renut::d3d::port::Handle_D3DArrayTexture_GetArraySize(ctx, base);
    case kD3DDevice_GetRenderTarget: return renut::d3d::port::Handle_D3DDevice_GetRenderTarget(ctx, base);
    case kD3DDevice_GetDepthStencilSurface: return renut::d3d::port::Handle_D3DDevice_GetDepthStencilSurface(ctx, base);
    case kD3DDevice_GetStreamSource: return renut::d3d::port::Handle_D3DDevice_GetStreamSource(ctx, base);
    case kD3DDevice_GetViewport: return renut::d3d::port::Handle_D3DDevice_GetViewport(ctx, base);
    case kD3DDevice_SetVertexFetchConstant: return renut::d3d::port::Handle_D3DDevice_SetVertexFetchConstant(ctx, base);
    case kD3DDevice_EndIndexedVertices: return renut::d3d::port::Handle_D3DDevice_EndIndexedVertices(ctx, base);
    case kD3DDevice_GetDisplayMode: return renut::d3d::port::Handle_D3DDevice_GetDisplayMode(ctx, base);
    case kD3DDevice_SetRenderState_ZEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_ZEnable(ctx, base);
    case kD3DDevice_SetRenderState_ZFunc: return renut::d3d::port::Handle_D3DDevice_SetRenderState_ZFunc(ctx, base);
    case kD3DDevice_SetRenderState_ZWriteEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_ZWriteEnable(ctx, base);
    case kD3DDevice_SetRenderState_FillMode: return renut::d3d::port::Handle_D3DDevice_SetRenderState_FillMode(ctx, base);
    case kD3DDevice_SetRenderState_CullMode: return renut::d3d::port::Handle_D3DDevice_SetRenderState_CullMode(ctx, base);
    case kD3DDevice_SetRenderState_AlphaBlendEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_AlphaBlendEnable(ctx, base);
    case kD3DDevice_SetRenderState_SeparateAlphaBlendEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_SeparateAlphaBlendEnable(ctx, base);
    case kD3DDevice_SetRenderState_BlendFactor: return renut::d3d::port::Handle_D3DDevice_SetRenderState_BlendFactor(ctx, base);
    case kD3DDevice_SetRenderState_SrcBlend: return renut::d3d::port::Handle_D3DDevice_SetRenderState_SrcBlend(ctx, base);
    case kD3DDevice_SetRenderState_DestBlend: return renut::d3d::port::Handle_D3DDevice_SetRenderState_DestBlend(ctx, base);
    case kD3DDevice_SetRenderState_BlendOp: return renut::d3d::port::Handle_D3DDevice_SetRenderState_BlendOp(ctx, base);
    case kD3DDevice_SetRenderState_SrcBlendAlpha: return renut::d3d::port::Handle_D3DDevice_SetRenderState_SrcBlendAlpha(ctx, base);
    case kD3DDevice_SetRenderState_DestBlendAlpha: return renut::d3d::port::Handle_D3DDevice_SetRenderState_DestBlendAlpha(ctx, base);
    case kD3DDevice_SetRenderState_BlendOpAlpha: return renut::d3d::port::Handle_D3DDevice_SetRenderState_BlendOpAlpha(ctx, base);
    case kD3DDevice_SetRenderState_AlphaTestEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_AlphaTestEnable(ctx, base);
    case kD3DDevice_SetRenderState_AlphaRef: return renut::d3d::port::Handle_D3DDevice_SetRenderState_AlphaRef(ctx, base);
    case kD3DDevice_SetRenderState_AlphaFunc: return renut::d3d::port::Handle_D3DDevice_SetRenderState_AlphaFunc(ctx, base);
    case kD3DDevice_SetRenderState_StencilEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_StencilEnable(ctx, base);
    case kD3DDevice_SetRenderState_TwoSidedStencilMode: return renut::d3d::port::Handle_D3DDevice_SetRenderState_TwoSidedStencilMode(ctx, base);
    case kD3DDevice_SetRenderState_StencilFail: return renut::d3d::port::Handle_D3DDevice_SetRenderState_StencilFail(ctx, base);
    case kD3DDevice_SetRenderState_StencilZFail: return renut::d3d::port::Handle_D3DDevice_SetRenderState_StencilZFail(ctx, base);
    case kD3DDevice_SetRenderState_StencilPass: return renut::d3d::port::Handle_D3DDevice_SetRenderState_StencilPass(ctx, base);
    case kD3DDevice_SetRenderState_StencilFunc: return renut::d3d::port::Handle_D3DDevice_SetRenderState_StencilFunc(ctx, base);
    case kD3DDevice_SetRenderState_StencilRef: return renut::d3d::port::Handle_D3DDevice_SetRenderState_StencilRef(ctx, base);
    case kD3DDevice_SetRenderState_StencilMask: return renut::d3d::port::Handle_D3DDevice_SetRenderState_StencilMask(ctx, base);
    case kD3DDevice_SetRenderState_StencilWriteMask: return renut::d3d::port::Handle_D3DDevice_SetRenderState_StencilWriteMask(ctx, base);
    case kD3DDevice_SetRenderState_CCWStencilFail: return renut::d3d::port::Handle_D3DDevice_SetRenderState_CCWStencilFail(ctx, base);
    case kD3DDevice_SetRenderState_CCWStencilZFail: return renut::d3d::port::Handle_D3DDevice_SetRenderState_CCWStencilZFail(ctx, base);
    case kD3DDevice_SetRenderState_CCWStencilPass: return renut::d3d::port::Handle_D3DDevice_SetRenderState_CCWStencilPass(ctx, base);
    case kD3DDevice_SetRenderState_CCWStencilFunc: return renut::d3d::port::Handle_D3DDevice_SetRenderState_CCWStencilFunc(ctx, base);
    case kD3DDevice_SetRenderState_CCWStencilRef: return renut::d3d::port::Handle_D3DDevice_SetRenderState_CCWStencilRef(ctx, base);
    case kD3DDevice_SetRenderState_CCWStencilMask: return renut::d3d::port::Handle_D3DDevice_SetRenderState_CCWStencilMask(ctx, base);
    case kD3DDevice_SetRenderState_CCWStencilWriteMask: return renut::d3d::port::Handle_D3DDevice_SetRenderState_CCWStencilWriteMask(ctx, base);
    case kD3DDevice_SetRenderState_ClipPlaneEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_ClipPlaneEnable(ctx, base);
    case kD3DDevice_SetRenderState_PointSize: return renut::d3d::port::Handle_D3DDevice_SetRenderState_PointSize(ctx, base);
    case kD3DDevice_SetRenderState_PointSizeMin: return renut::d3d::port::Handle_D3DDevice_SetRenderState_PointSizeMin(ctx, base);
    case kD3DDevice_SetRenderState_PointSpriteEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_PointSpriteEnable(ctx, base);
    case kD3DDevice_SetRenderState_PointSizeMax: return renut::d3d::port::Handle_D3DDevice_SetRenderState_PointSizeMax(ctx, base);
    case kD3DDevice_SetRenderState_MultiSampleAntiAlias: return renut::d3d::port::Handle_D3DDevice_SetRenderState_MultiSampleAntiAlias(ctx, base);
    case kD3DDevice_SetRenderState_MultiSampleMask: return renut::d3d::port::Handle_D3DDevice_SetRenderState_MultiSampleMask(ctx, base);
    case kD3DDevice_SetRenderState_ScissorTestEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_ScissorTestEnable(ctx, base);
    case kD3DDevice_SetRenderState_SlopeScaleDepthBias: return renut::d3d::port::Handle_D3DDevice_SetRenderState_SlopeScaleDepthBias(ctx, base);
    case kD3DDevice_SetRenderState_DepthBias: return renut::d3d::port::Handle_D3DDevice_SetRenderState_DepthBias(ctx, base);
    case kD3DDevice_SetRenderState_ColorWriteEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_ColorWriteEnable(ctx, base);
    case kD3DDevice_SetRenderState_ColorWriteEnable1: return renut::d3d::port::Handle_D3DDevice_SetRenderState_ColorWriteEnable1(ctx, base);
    case kD3DDevice_SetRenderState_ColorWriteEnable2: return renut::d3d::port::Handle_D3DDevice_SetRenderState_ColorWriteEnable2(ctx, base);
    case kD3DDevice_SetRenderState_ColorWriteEnable3: return renut::d3d::port::Handle_D3DDevice_SetRenderState_ColorWriteEnable3(ctx, base);
    case kD3DDevice_SetRenderState_TessellationMode: return renut::d3d::port::Handle_D3DDevice_SetRenderState_TessellationMode(ctx, base);
    case kD3DDevice_SetRenderState_MinTessellationLevel: return renut::d3d::port::Handle_D3DDevice_SetRenderState_MinTessellationLevel(ctx, base);
    case kD3DDevice_SetRenderState_MaxTessellationLevel: return renut::d3d::port::Handle_D3DDevice_SetRenderState_MaxTessellationLevel(ctx, base);
    case kD3DDevice_SetRenderState_Wrap0: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap0(ctx, base);
    case kD3DDevice_SetRenderState_Wrap1: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap1(ctx, base);
    case kD3DDevice_SetRenderState_Wrap2: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap2(ctx, base);
    case kD3DDevice_SetRenderState_Wrap3: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap3(ctx, base);
    case kD3DDevice_SetRenderState_Wrap4: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap4(ctx, base);
    case kD3DDevice_SetRenderState_Wrap5: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap5(ctx, base);
    case kD3DDevice_SetRenderState_Wrap6: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap6(ctx, base);
    case kD3DDevice_SetRenderState_Wrap7: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap7(ctx, base);
    case kD3DDevice_SetRenderState_Wrap8: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap8(ctx, base);
    case kD3DDevice_SetRenderState_Wrap9: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap9(ctx, base);
    case kD3DDevice_SetRenderState_Wrap10: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap10(ctx, base);
    case kD3DDevice_SetRenderState_Wrap11: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap11(ctx, base);
    case kD3DDevice_SetRenderState_Wrap12: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap12(ctx, base);
    case kD3DDevice_SetRenderState_Wrap13: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap13(ctx, base);
    case kD3DDevice_SetRenderState_Wrap14: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap14(ctx, base);
    case kD3DDevice_SetRenderState_Wrap15: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Wrap15(ctx, base);
    case kD3DDevice_SetRenderState_ViewportEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_ViewportEnable(ctx, base);
    case kD3DDevice_SetRenderState_HighPrecisionBlendEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_HighPrecisionBlendEnable(ctx, base);
    case kD3DDevice_SetRenderState_HighPrecisionBlendEnable1: return renut::d3d::port::Handle_D3DDevice_SetRenderState_HighPrecisionBlendEnable1(ctx, base);
    case kD3DDevice_SetRenderState_HighPrecisionBlendEnable2: return renut::d3d::port::Handle_D3DDevice_SetRenderState_HighPrecisionBlendEnable2(ctx, base);
    case kD3DDevice_SetRenderState_HighPrecisionBlendEnable3: return renut::d3d::port::Handle_D3DDevice_SetRenderState_HighPrecisionBlendEnable3(ctx, base);
    case kD3DDevice_SetRenderState_HalfPixelOffset: return renut::d3d::port::Handle_D3DDevice_SetRenderState_HalfPixelOffset(ctx, base);
    case kD3DDevice_SetRenderState_PrimitiveResetEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_PrimitiveResetEnable(ctx, base);
    case kD3DDevice_SetRenderState_PrimitiveResetIndex: return renut::d3d::port::Handle_D3DDevice_SetRenderState_PrimitiveResetIndex(ctx, base);
    case kD3DDevice_SetRenderState_AlphaToMaskEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_AlphaToMaskEnable(ctx, base);
    case kD3DDevice_SetRenderState_AlphaToMaskOffsets: return renut::d3d::port::Handle_D3DDevice_SetRenderState_AlphaToMaskOffsets(ctx, base);
    case kD3DDevice_SetRenderState_GuardBand_X: return renut::d3d::port::Handle_D3DDevice_SetRenderState_GuardBand_X(ctx, base);
    case kD3DDevice_SetRenderState_GuardBand_Y: return renut::d3d::port::Handle_D3DDevice_SetRenderState_GuardBand_Y(ctx, base);
    case kD3DDevice_SetRenderState_DiscardBand_X: return renut::d3d::port::Handle_D3DDevice_SetRenderState_DiscardBand_X(ctx, base);
    case kD3DDevice_SetRenderState_DiscardBand_Y: return renut::d3d::port::Handle_D3DDevice_SetRenderState_DiscardBand_Y(ctx, base);
    case kD3DDevice_SetRenderState_HiStencilEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_HiStencilEnable(ctx, base);
    case kD3DDevice_SetRenderState_HiStencilWriteEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_HiStencilWriteEnable(ctx, base);
    case kD3DDevice_SetRenderState_HiStencilFunc: return renut::d3d::port::Handle_D3DDevice_SetRenderState_HiStencilFunc(ctx, base);
    case kD3DDevice_SetRenderState_HiStencilRef: return renut::d3d::port::Handle_D3DDevice_SetRenderState_HiStencilRef(ctx, base);
    case kD3DDevice_SetRenderState_PresentInterval: return renut::d3d::port::Handle_D3DDevice_SetRenderState_PresentInterval(ctx, base);
    case kD3DDevice_SetRenderState_PresentImmediateThreshold: return renut::d3d::port::Handle_D3DDevice_SetRenderState_PresentImmediateThreshold(ctx, base);
    case kD3DDevice_SetRenderState_HiZEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_HiZEnable(ctx, base);
    case kD3DDevice_SetRenderState_HiZWriteEnable: return renut::d3d::port::Handle_D3DDevice_SetRenderState_HiZWriteEnable(ctx, base);
    case kD3DDevice_SetRenderState_LastPixel: return renut::d3d::port::Handle_D3DDevice_SetRenderState_LastPixel(ctx, base);
    case kD3DDevice_SetRenderState_LineWidth: return renut::d3d::port::Handle_D3DDevice_SetRenderState_LineWidth(ctx, base);
    case kD3DDevice_SetRenderState_Buffer2Frames: return renut::d3d::port::Handle_D3DDevice_SetRenderState_Buffer2Frames(ctx, base);
    case kD3DDevice_SetSamplerState_AddressU: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_AddressU(ctx, base);
    case kD3DDevice_SetSamplerState_AddressV: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_AddressV(ctx, base);
    case kD3DDevice_SetSamplerState_AddressW: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_AddressW(ctx, base);
    case kD3DDevice_SetSamplerState_BorderColor: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_BorderColor(ctx, base);
    case kD3DDevice_SetSamplerState_MagFilter: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_MagFilter(ctx, base);
    case kD3DDevice_SetSamplerState_MinFilter: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_MinFilter(ctx, base);
    case kD3DDevice_SetSamplerState_MipFilter: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_MipFilter(ctx, base);
    case kD3DDevice_SetSamplerState_MipMapLodBias: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_MipMapLodBias(ctx, base);
    case kD3DDevice_SetSamplerState_MaxMipLevel: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_MaxMipLevel(ctx, base);
    case kD3DDevice_SetSamplerState_MaxAnisotropy: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_MaxAnisotropy(ctx, base);
    case kD3DDevice_SetSamplerState_MagFilterZ: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_MagFilterZ(ctx, base);
    case kD3DDevice_SetSamplerState_MinFilterZ: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_MinFilterZ(ctx, base);
    case kD3DDevice_SetSamplerState_SeparateZFilterEnable: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_SeparateZFilterEnable(ctx, base);
    case kD3DDevice_SetSamplerState_MinMipLevel: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_MinMipLevel(ctx, base);
    case kD3DDevice_SetSamplerState_TrilinearThreshold: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_TrilinearThreshold(ctx, base);
    case kD3DDevice_SetSamplerState_AnisotropyBias: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_AnisotropyBias(ctx, base);
    case kD3DDevice_SetSamplerState_HGradientExpBias: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_HGradientExpBias(ctx, base);
    case kD3DDevice_SetSamplerState_VGradientExpBias: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_VGradientExpBias(ctx, base);
    case kD3DDevice_SetSamplerState_WhiteBorderColorW: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_WhiteBorderColorW(ctx, base);
    case kD3DDevice_SetSamplerState_PointBorderEnable: return renut::d3d::port::Handle_D3DDevice_SetSamplerState_PointBorderEnable(ctx, base);
    case kD3DDevice_SetClipPlane: return renut::d3d::port::Handle_D3DDevice_SetClipPlane(ctx, base);
    case kD3DDevice_SetVertexShaderConstantB: return renut::d3d::port::Handle_D3DDevice_SetVertexShaderConstantB(ctx, base);
    case kD3DDevice_SetPixelShaderConstantB: return renut::d3d::port::Handle_D3DDevice_SetPixelShaderConstantB(ctx, base);
    case kD3DDevice_SetVertexShaderConstantI: return renut::d3d::port::Handle_D3DDevice_SetVertexShaderConstantI(ctx, base);
    case kD3DDevice_SetPixelShaderConstantI: return renut::d3d::port::Handle_D3DDevice_SetPixelShaderConstantI(ctx, base);
    case kD3DDevice_SetTexture: return renut::d3d::port::Handle_D3DDevice_SetTexture(ctx, base);
    case kD3DDevice_SetTexture_Inline: return renut::d3d::port::Handle_D3DDevice_SetTexture_Inline(ctx, base);
    case kD3DDevice_SetStreamSource: return renut::d3d::port::Handle_D3DDevice_SetStreamSource(ctx, base);
    case kD3DDevice_SetIndices: return renut::d3d::port::Handle_D3DDevice_SetIndices(ctx, base);
    case kD3DDevice_SetVertexDeclaration: return renut::d3d::port::Handle_D3DDevice_SetVertexDeclaration(ctx, base);
    case kD3DDevice_SetViewport: return renut::d3d::port::Handle_D3DDevice_SetViewport(ctx, base);
    case kD3D_SetViewport: return renut::d3d::port::Handle_D3D_SetViewport(ctx, base);
    case kD3DDevice_SetScissorRect: return renut::d3d::port::Handle_D3DDevice_SetScissorRect(ctx, base);
    case kD3DDevice_SetRenderTarget: return renut::d3d::port::Handle_D3DDevice_SetRenderTarget(ctx, base);
    case kD3DDevice_SetDepthStencilSurface: return renut::d3d::port::Handle_D3DDevice_SetDepthStencilSurface(ctx, base);
    case kD3DDevice_SetPredication: return renut::d3d::port::Handle_D3DDevice_SetPredication(ctx, base);
    case kD3DDevice_SetCommandBufferPredication: return renut::d3d::port::Handle_D3DDevice_SetCommandBufferPredication(ctx, base);
    case kD3DDevice_SetShaderGPRAllocation: return renut::d3d::port::Handle_D3DDevice_SetShaderGPRAllocation(ctx, base);
    case kD3DDevice_SetScreenExtentQueryMode: return renut::d3d::port::Handle_D3DDevice_SetScreenExtentQueryMode(ctx, base);
    case kD3DDevice_FlushHiZStencil: return renut::d3d::port::Handle_D3DDevice_FlushHiZStencil(ctx, base);
    case kD3DDevice_UnsetAll: return renut::d3d::port::Handle_D3DDevice_UnsetAll(ctx, base);
    case kD3DDevice_BeginCommandBuffer: return renut::d3d::port::Handle_D3DDevice_BeginCommandBuffer(ctx, base);
    case kD3DDevice_EndCommandBuffer: return renut::d3d::port::Handle_D3DDevice_EndCommandBuffer(ctx, base);
    case kD3DDevice_RunCommandBuffer: return renut::d3d::port::Handle_D3DDevice_RunCommandBuffer(ctx, base);
    case kD3DDevice_Clear: return renut::d3d::port::Handle_D3DDevice_Clear(ctx, base);
    case kD3DDevice_ClearF: return renut::d3d::port::Handle_D3DDevice_ClearF(ctx, base);
    case kD3DDevice_Present: return renut::d3d::port::Handle_D3DDevice_Present(ctx, base);
    case kD3DDevice_SetScalerParameters: return renut::d3d::port::Handle_D3DDevice_SetScalerParameters(ctx, base);
    case kD3DDevice_InsertCallback: return renut::d3d::port::Handle_D3DDevice_InsertCallback(ctx, base);
    case kD3DDevice_DrawIndexedVerticesUP: return renut::d3d::port::Handle_D3DDevice_DrawIndexedVerticesUP(ctx, base);
    case kD3DDevice_BeginExport: return renut::d3d::port::Handle_D3DDevice_BeginExport(ctx, base);
    case kD3DDevice_EndExport: return renut::d3d::port::Handle_D3DDevice_EndExport(ctx, base);
    case kD3D_InitializeHardwareDevice: return renut::d3d::port::Handle_D3D_InitializeHardwareDevice(ctx, base);
    case kD3DDevice_Swap: return renut::d3d::port::Handle_D3DDevice_Swap(ctx, base);
    case kD3DDevice_BeginTiling: return renut::d3d::port::Handle_D3DDevice_BeginTiling(ctx, base);
    case kD3DDevice_EndTiling: return renut::d3d::port::Handle_D3DDevice_EndTiling(ctx, base);
    case kD3D_AllocateEdramMemory: return renut::d3d::port::Handle_D3D_AllocateEdramMemory(ctx, base);
    case kD3DDevice_GetRenderState_ZEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_ZEnable(ctx, base);
    case kD3DDevice_GetRenderState_ZFunc: return renut::d3d::port::Handle_D3DDevice_GetRenderState_ZFunc(ctx, base);
    case kD3DDevice_GetRenderState_ZWriteEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_ZWriteEnable(ctx, base);
    case kD3DDevice_GetRenderState_FillMode: return renut::d3d::port::Handle_D3DDevice_GetRenderState_FillMode(ctx, base);
    case kD3DDevice_GetRenderState_CullMode: return renut::d3d::port::Handle_D3DDevice_GetRenderState_CullMode(ctx, base);
    case kD3DDevice_GetRenderState_AlphaBlendEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_AlphaBlendEnable(ctx, base);
    case kD3DDevice_GetRenderState_SeparateAlphaBlendEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_SeparateAlphaBlendEnable(ctx, base);
    case kD3DDevice_GetRenderState_BlendFactor: return renut::d3d::port::Handle_D3DDevice_GetRenderState_BlendFactor(ctx, base);
    case kD3DDevice_GetRenderState_SrcBlend: return renut::d3d::port::Handle_D3DDevice_GetRenderState_SrcBlend(ctx, base);
    case kD3DDevice_GetRenderState_DestBlend: return renut::d3d::port::Handle_D3DDevice_GetRenderState_DestBlend(ctx, base);
    case kD3DDevice_GetRenderState_BlendOp: return renut::d3d::port::Handle_D3DDevice_GetRenderState_BlendOp(ctx, base);
    case kD3DDevice_GetRenderState_SrcBlendAlpha: return renut::d3d::port::Handle_D3DDevice_GetRenderState_SrcBlendAlpha(ctx, base);
    case kD3DDevice_GetRenderState_DestBlendAlpha: return renut::d3d::port::Handle_D3DDevice_GetRenderState_DestBlendAlpha(ctx, base);
    case kD3DDevice_GetRenderState_BlendOpAlpha: return renut::d3d::port::Handle_D3DDevice_GetRenderState_BlendOpAlpha(ctx, base);
    case kD3DDevice_GetRenderState_AlphaTestEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_AlphaTestEnable(ctx, base);
    case kD3DDevice_GetRenderState_AlphaRef: return renut::d3d::port::Handle_D3DDevice_GetRenderState_AlphaRef(ctx, base);
    case kD3DDevice_GetRenderState_AlphaFunc: return renut::d3d::port::Handle_D3DDevice_GetRenderState_AlphaFunc(ctx, base);
    case kD3DDevice_GetRenderState_StencilEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_StencilEnable(ctx, base);
    case kD3DDevice_GetRenderState_TwoSidedStencilMode: return renut::d3d::port::Handle_D3DDevice_GetRenderState_TwoSidedStencilMode(ctx, base);
    case kD3DDevice_GetRenderState_StencilFail: return renut::d3d::port::Handle_D3DDevice_GetRenderState_StencilFail(ctx, base);
    case kD3DDevice_GetRenderState_StencilZFail: return renut::d3d::port::Handle_D3DDevice_GetRenderState_StencilZFail(ctx, base);
    case kD3DDevice_GetRenderState_StencilPass: return renut::d3d::port::Handle_D3DDevice_GetRenderState_StencilPass(ctx, base);
    case kD3DDevice_GetRenderState_StencilFunc: return renut::d3d::port::Handle_D3DDevice_GetRenderState_StencilFunc(ctx, base);
    case kD3DDevice_GetRenderState_StencilRef: return renut::d3d::port::Handle_D3DDevice_GetRenderState_StencilRef(ctx, base);
    case kD3DDevice_GetRenderState_StencilMask: return renut::d3d::port::Handle_D3DDevice_GetRenderState_StencilMask(ctx, base);
    case kD3DDevice_GetRenderState_StencilWriteMask: return renut::d3d::port::Handle_D3DDevice_GetRenderState_StencilWriteMask(ctx, base);
    case kD3DDevice_GetRenderState_CCWStencilFail: return renut::d3d::port::Handle_D3DDevice_GetRenderState_CCWStencilFail(ctx, base);
    case kD3DDevice_GetRenderState_CCWStencilZFail: return renut::d3d::port::Handle_D3DDevice_GetRenderState_CCWStencilZFail(ctx, base);
    case kD3DDevice_GetRenderState_CCWStencilPass: return renut::d3d::port::Handle_D3DDevice_GetRenderState_CCWStencilPass(ctx, base);
    case kD3DDevice_GetRenderState_CCWStencilFunc: return renut::d3d::port::Handle_D3DDevice_GetRenderState_CCWStencilFunc(ctx, base);
    case kD3DDevice_GetRenderState_CCWStencilRef: return renut::d3d::port::Handle_D3DDevice_GetRenderState_CCWStencilRef(ctx, base);
    case kD3DDevice_GetRenderState_CCWStencilMask: return renut::d3d::port::Handle_D3DDevice_GetRenderState_CCWStencilMask(ctx, base);
    case kD3DDevice_GetRenderState_CCWStencilWriteMask: return renut::d3d::port::Handle_D3DDevice_GetRenderState_CCWStencilWriteMask(ctx, base);
    case kD3DDevice_GetRenderState_ClipPlaneEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_ClipPlaneEnable(ctx, base);
    case kD3DDevice_GetRenderState_PointSize: return renut::d3d::port::Handle_D3DDevice_GetRenderState_PointSize(ctx, base);
    case kD3DDevice_GetRenderState_PointSizeMin: return renut::d3d::port::Handle_D3DDevice_GetRenderState_PointSizeMin(ctx, base);
    case kD3DDevice_GetRenderState_PointSpriteEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_PointSpriteEnable(ctx, base);
    case kD3DDevice_GetRenderState_PointSizeMax: return renut::d3d::port::Handle_D3DDevice_GetRenderState_PointSizeMax(ctx, base);
    case kD3DDevice_GetRenderState_MultiSampleAntiAlias: return renut::d3d::port::Handle_D3DDevice_GetRenderState_MultiSampleAntiAlias(ctx, base);
    case kD3DDevice_GetRenderState_MultiSampleMask: return renut::d3d::port::Handle_D3DDevice_GetRenderState_MultiSampleMask(ctx, base);
    case kD3DDevice_GetRenderState_ScissorTestEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_ScissorTestEnable(ctx, base);
    case kD3DDevice_GetRenderState_SlopeScaleDepthBias: return renut::d3d::port::Handle_D3DDevice_GetRenderState_SlopeScaleDepthBias(ctx, base);
    case kD3DDevice_GetRenderState_DepthBias: return renut::d3d::port::Handle_D3DDevice_GetRenderState_DepthBias(ctx, base);
    case kD3DDevice_GetRenderState_ColorWriteEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_ColorWriteEnable(ctx, base);
    case kD3DDevice_GetRenderState_ColorWriteEnable1: return renut::d3d::port::Handle_D3DDevice_GetRenderState_ColorWriteEnable1(ctx, base);
    case kD3DDevice_GetRenderState_ColorWriteEnable2: return renut::d3d::port::Handle_D3DDevice_GetRenderState_ColorWriteEnable2(ctx, base);
    case kD3DDevice_GetRenderState_ColorWriteEnable3: return renut::d3d::port::Handle_D3DDevice_GetRenderState_ColorWriteEnable3(ctx, base);
    case kD3DDevice_GetRenderState_TessellationMode: return renut::d3d::port::Handle_D3DDevice_GetRenderState_TessellationMode(ctx, base);
    case kD3DDevice_GetRenderState_MinTessellationLevel: return renut::d3d::port::Handle_D3DDevice_GetRenderState_MinTessellationLevel(ctx, base);
    case kD3DDevice_GetRenderState_MaxTessellationLevel: return renut::d3d::port::Handle_D3DDevice_GetRenderState_MaxTessellationLevel(ctx, base);
    case kD3DDevice_GetRenderState_Wrap0: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap0(ctx, base);
    case kD3DDevice_GetRenderState_Wrap1: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap1(ctx, base);
    case kD3DDevice_GetRenderState_Wrap2: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap2(ctx, base);
    case kD3DDevice_GetRenderState_Wrap3: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap3(ctx, base);
    case kD3DDevice_GetRenderState_Wrap4: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap4(ctx, base);
    case kD3DDevice_GetRenderState_Wrap5: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap5(ctx, base);
    case kD3DDevice_GetRenderState_Wrap6: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap6(ctx, base);
    case kD3DDevice_GetRenderState_Wrap7: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap7(ctx, base);
    case kD3DDevice_GetRenderState_Wrap8: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap8(ctx, base);
    case kD3DDevice_GetRenderState_Wrap9: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap9(ctx, base);
    case kD3DDevice_GetRenderState_Wrap10: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap10(ctx, base);
    case kD3DDevice_GetRenderState_Wrap11: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap11(ctx, base);
    case kD3DDevice_GetRenderState_Wrap12: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap12(ctx, base);
    case kD3DDevice_GetRenderState_Wrap13: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap13(ctx, base);
    case kD3DDevice_GetRenderState_Wrap14: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap14(ctx, base);
    case kD3DDevice_GetRenderState_Wrap15: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Wrap15(ctx, base);
    case kD3DDevice_GetRenderState_ViewportEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_ViewportEnable(ctx, base);
    case kD3DDevice_GetRenderState_HighPrecisionBlendEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_HighPrecisionBlendEnable(ctx, base);
    case kD3DDevice_GetRenderState_HighPrecisionBlendEnable1: return renut::d3d::port::Handle_D3DDevice_GetRenderState_HighPrecisionBlendEnable1(ctx, base);
    case kD3DDevice_GetRenderState_HighPrecisionBlendEnable2: return renut::d3d::port::Handle_D3DDevice_GetRenderState_HighPrecisionBlendEnable2(ctx, base);
    case kD3DDevice_GetRenderState_HighPrecisionBlendEnable3: return renut::d3d::port::Handle_D3DDevice_GetRenderState_HighPrecisionBlendEnable3(ctx, base);
    case kD3DDevice_GetRenderState_HalfPixelOffset: return renut::d3d::port::Handle_D3DDevice_GetRenderState_HalfPixelOffset(ctx, base);
    case kD3DDevice_GetRenderState_PrimitiveResetEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_PrimitiveResetEnable(ctx, base);
    case kD3DDevice_GetRenderState_PrimitiveResetIndex: return renut::d3d::port::Handle_D3DDevice_GetRenderState_PrimitiveResetIndex(ctx, base);
    case kD3DDevice_GetRenderState_AlphaToMaskEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_AlphaToMaskEnable(ctx, base);
    case kD3DDevice_GetRenderState_AlphaToMaskOffsets: return renut::d3d::port::Handle_D3DDevice_GetRenderState_AlphaToMaskOffsets(ctx, base);
    case kD3DDevice_GetRenderState_GuardBand_X: return renut::d3d::port::Handle_D3DDevice_GetRenderState_GuardBand_X(ctx, base);
    case kD3DDevice_GetRenderState_GuardBand_Y: return renut::d3d::port::Handle_D3DDevice_GetRenderState_GuardBand_Y(ctx, base);
    case kD3DDevice_GetRenderState_DiscardBand_X: return renut::d3d::port::Handle_D3DDevice_GetRenderState_DiscardBand_X(ctx, base);
    case kD3DDevice_GetRenderState_DiscardBand_Y: return renut::d3d::port::Handle_D3DDevice_GetRenderState_DiscardBand_Y(ctx, base);
    case kD3DDevice_GetRenderState_HiStencilEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_HiStencilEnable(ctx, base);
    case kD3DDevice_GetRenderState_HiStencilWriteEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_HiStencilWriteEnable(ctx, base);
    case kD3DDevice_GetRenderState_HiStencilFunc: return renut::d3d::port::Handle_D3DDevice_GetRenderState_HiStencilFunc(ctx, base);
    case kD3DDevice_GetRenderState_HiStencilRef: return renut::d3d::port::Handle_D3DDevice_GetRenderState_HiStencilRef(ctx, base);
    case kD3DDevice_GetRenderState_PresentInterval: return renut::d3d::port::Handle_D3DDevice_GetRenderState_PresentInterval(ctx, base);
    case kD3DDevice_GetRenderState_PresentImmediateThreshold: return renut::d3d::port::Handle_D3DDevice_GetRenderState_PresentImmediateThreshold(ctx, base);
    case kD3DDevice_GetRenderState_HiZEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_HiZEnable(ctx, base);
    case kD3DDevice_GetRenderState_HiZWriteEnable: return renut::d3d::port::Handle_D3DDevice_GetRenderState_HiZWriteEnable(ctx, base);
    case kD3DDevice_GetRenderState_LastPixel: return renut::d3d::port::Handle_D3DDevice_GetRenderState_LastPixel(ctx, base);
    case kD3DDevice_GetRenderState_LineWidth: return renut::d3d::port::Handle_D3DDevice_GetRenderState_LineWidth(ctx, base);
    case kD3DDevice_GetRenderState_Buffer2Frames: return renut::d3d::port::Handle_D3DDevice_GetRenderState_Buffer2Frames(ctx, base);
    case kD3DDevice_GetSamplerState_AddressU: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_AddressU(ctx, base);
    case kD3DDevice_GetSamplerState_AddressV: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_AddressV(ctx, base);
    case kD3DDevice_GetSamplerState_AddressW: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_AddressW(ctx, base);
    case kD3DDevice_GetSamplerState_BorderColor: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_BorderColor(ctx, base);
    case kD3DDevice_GetSamplerState_MagFilter: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_MagFilter(ctx, base);
    case kD3DDevice_GetSamplerState_MinFilter: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_MinFilter(ctx, base);
    case kD3DDevice_GetSamplerState_MipFilter: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_MipFilter(ctx, base);
    case kD3DDevice_GetSamplerState_MipMapLodBias: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_MipMapLodBias(ctx, base);
    case kD3DDevice_GetSamplerState_MaxMipLevel: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_MaxMipLevel(ctx, base);
    case kD3DDevice_GetSamplerState_MaxAnisotropy: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_MaxAnisotropy(ctx, base);
    case kD3DDevice_GetSamplerState_MagFilterZ: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_MagFilterZ(ctx, base);
    case kD3DDevice_GetSamplerState_MinFilterZ: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_MinFilterZ(ctx, base);
    case kD3DDevice_GetSamplerState_SeparateZFilterEnable: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_SeparateZFilterEnable(ctx, base);
    case kD3DDevice_GetSamplerState_MinMipLevel: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_MinMipLevel(ctx, base);
    case kD3DDevice_GetSamplerState_TrilinearThreshold: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_TrilinearThreshold(ctx, base);
    case kD3DDevice_GetSamplerState_AnisotropyBias: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_AnisotropyBias(ctx, base);
    case kD3DDevice_GetSamplerState_HGradientExpBias: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_HGradientExpBias(ctx, base);
    case kD3DDevice_GetSamplerState_VGradientExpBias: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_VGradientExpBias(ctx, base);
    case kD3DDevice_GetSamplerState_WhiteBorderColorW: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_WhiteBorderColorW(ctx, base);
    case kD3DDevice_GetSamplerState_PointBorderEnable: return renut::d3d::port::Handle_D3DDevice_GetSamplerState_PointBorderEnable(ctx, base);
    case kD3D_UnlockResource: return renut::d3d::port::Handle_D3D_UnlockResource(ctx, base);
    case kD3D_Get2DSurfaceDesc: return renut::d3d::port::Handle_D3D_Get2DSurfaceDesc(ctx, base);
    case kD3D_Get3DSurfaceDesc: return renut::d3d::port::Handle_D3D_Get3DSurfaceDesc(ctx, base);
    case kD3D_BlockSizeOfGpuFormat: return renut::d3d::port::Handle_D3D_BlockSizeOfGpuFormat(ctx, base);
    case kD3D_GetMaxMipLevels: return renut::d3d::port::Handle_D3D_GetMaxMipLevels(ctx, base);
    case kD3D_GetTextureDimensions: return renut::d3d::port::Handle_D3D_GetTextureDimensions(ctx, base);
    case kD3D_AlignTextureDimensions: return renut::d3d::port::Handle_D3D_AlignTextureDimensions(ctx, base);
    case kD3D_GetMipTailLevelOffsetCoords: return renut::d3d::port::Handle_D3D_GetMipTailLevelOffsetCoords(ctx, base);
    case kD3D_FindTextureSize: return renut::d3d::port::Handle_D3D_FindTextureSize(ctx, base);
    case kD3D_SetTextureHeader: return renut::d3d::port::Handle_D3D_SetTextureHeader(ctx, base);
    case kD3D_InitializePresentationParameters: return renut::d3d::port::Handle_D3D_InitializePresentationParameters(ctx, base);
    case kVisibility_UpdateObjectViews: return renut::d3d::port::Handle_Visibility_UpdateObjectViews(ctx, base);
    case kVisibility_TestQueueEntry: return renut::d3d::port::Handle_Visibility_TestQueueEntry(ctx, base);
    case kVisibility_QueuePart: return renut::d3d::port::Handle_Visibility_QueuePart(ctx, base);
    default: return false;
  }
}

// Called for every intercepted function. Returns true if a handler took it.
inline bool Enter(Function function, PPCContext& ctx, uint8_t* base) {
  if (int32_t every = ReportEvery()) {
    counts[function].fetch_add(1, std::memory_order_relaxed);
    if (function == kD3DDevice_Swap) {
      static std::atomic<uint32_t> swaps{0};
      if ((++swaps % uint32_t(every)) == 0) {
        Report();
      }
    }
  }
  bool taken = renut::native_d3d::OnEnter(function, ctx, base);
  if (!taken) {
    taken = DispatchDirect(function, ctx, base);
  }
  return taken;
}

}  // namespace

// Called after the original (or a handler) ran; `r3`/`r4` are the arguments
// it was called with.
inline void Leave(Function function, uint32_t r3, uint32_t r4, PPCContext& ctx, uint8_t* base) {
  renut::native_d3d::OnLeave(function, r3, ctx, base);
  switch (function) {
    case kXGRegisterVertexShader:
      DumpShaderObject(base, r3, true);
      break;
    case kXGRegisterPixelShader:
      DumpShaderObject(base, r3, false);
      break;
    case kD3DDevice_CreateVertexShader:
      DumpShaderObject(base, ctx.r3.u32, true);
      break;
    case kD3DDevice_CreatePixelShader:
      DumpShaderObject(base, ctx.r3.u32, false);
      break;
    default:
      break;
  }
}

void SetShaderDumpDirectory(std::string directory) {
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  std::lock_guard lock(dump_mutex);
  dump_directory = std::move(directory);
  // Files from earlier sessions count as dumped.
  for (const auto& entry : std::filesystem::directory_iterator(dump_directory, error)) {
    auto name = entry.path().stem().string();
    if (name.size() > 3) {
      // A stray file in the directory is not a dump: skip what does not parse.
      char* end = nullptr;
      const std::string digits = name.substr(3);
      const unsigned long long hash = std::strtoull(digits.c_str(), &end, 16);
      if (end && end != digits.c_str() && !*end) dumped.insert(hash);
    }
  }
}

}  // namespace renut::d3d

// The hooks: one REX_HOOK_RAW per entry of hooks/functions.h. They are strong definitions
// of the recompiled functions' weak symbols; the generated body stays reachable as
// __imp__<name>.
namespace renut::d3d {
namespace {

using Original = void (*)(PPCContext& __restrict, uint8_t*);

// One intercepted call: Enter may take it (a handler or the native front end),
// otherwise the generated body runs, and Leave sees the arguments it was given.
// Forced inline so that the fence-polling D3D_CBlocker_Check, called tens of
// millions of times a second, costs what the macro it replaced did.
[[gnu::always_inline]] inline void Run(Function function, Original original, PPCContext& ctx,
                                       uint8_t* base) {
  const uint32_t r3 = ctx.r3.u32, r4 = ctx.r4.u32;
  if (!Enter(function, ctx, base)) {
    original(ctx, base);
  }
  Leave(function, r3, r4, ctx, base);
}

}  // namespace
}  // namespace renut::d3d

using namespace renut::d3d;

// What happens to a call is decided by native_d3d::OnEnter and the handlers (Run).
#define X(name)                \
  REX_EXTERN(__imp__##name);     \
  REX_HOOK_RAW(name) { Run(k##name, __imp__##name, ctx, base); }
#include "d3d/hooks/functions.h"
#undef X
