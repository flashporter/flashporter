// flash.display3D.textures.Texture written in AS3 (tools/as2c/lib): a picture the fragment
// program samples (AGAL `tex`). The software reference keeps the uploaded BitmapData and samples
// it in flash/stage3d_render.c (nearest / linear, clamp / repeat).
package flash.display3D.textures
{
	import flash.display.BitmapData;
	import flash.display3D.Stage3DRender;
	import flash.geom.Point;
	import flash.geom.Rectangle;
	import flash.utils.ByteArray;

	public class Texture extends TextureBase
	{
		public function Texture(width:int, height:int, format:String = "bgra")
		{
			super(width, height, format);
		}

		public function uploadFromBitmapData(source:BitmapData, miplevel:uint = 0):void
		{
			if (source == null) {
				return;
			}
			if (miplevel != 0) {
				// Flash uploads each mip level separately; the renderer generates the chain
				// from level 0, this call opts the texture into mipmapping.
				if (bitmapData != null) {
					Stage3DRender.setTextureMeta(bitmapData, textureGpuFormat(format), true);
				}
				return;
			}
			// a copy, as Flash's upload is: the texture does not follow later writes to the source.
			// Dynamic textures upload every frame: reuse the same BitmapData so the GPU texture
			// cache keeps its key and only re-swizzles the updated pixels (stable pointer).
			if (bitmapData == null || bitmapData.width != source.width || bitmapData.height != source.height ||
				bitmapData.transparent != source.transparent) {
				bitmapData = source.clone();
				Stage3DRender.texturePremultiply(bitmapData);
			} else {
				Stage3DRender.textureUpdate(bitmapData, source);
			}
			width = source.width;
			height = source.height;
			Stage3DRender.setTextureMeta(bitmapData, textureGpuFormat(format), false);
		}

		public function uploadFromByteArray(data:ByteArray, byteArrayOffset:uint, miplevel:uint = 0):void
		{
			if (miplevel != 0 || data == null || width <= 0 || height <= 0) {
				return;
			}
			var code:int = textureFormatCode(format);
			if (code == 3 || code == 4) {
				return; // compressed bytes must arrive through uploadCompressedTextureFromByteArray
			}
			var picture:BitmapData = Stage3DRender.textureFromByteArray(width, height, code, data, byteArrayOffset);
			if (picture != null) {
				bitmapData = picture;
				Stage3DRender.setTextureMeta(picture, textureGpuFormat(format), false);
			}
		}

		public function uploadCompressedTextureFromByteArray(data:ByteArray, byteArrayOffset:uint, async:Boolean = false):void
		{
			uploadAtf(data, byteArrayOffset);
			if (async) {
				readySoon();
			}
		}

		private function uploadAtf(data:ByteArray, byteArrayOffset:uint):void
		{
			if (data == null || data.length < byteArrayOffset + 10) {
				return;
			}
			// ATF container (Starling AtfData / OpenFL ATFReader): "ATF", old header starts the
			// payload at 6, new file version (byte 6 == 255) at 12 with version at byte 7.
			if (data[byteArrayOffset] != 65 || data[byteArrayOffset + 1] != 84 || data[byteArrayOffset + 2] != 70) {
				return;
			}
			var version:int = 0;
			var pos:int;
			if (data[byteArrayOffset + 6] == 255) {
				version = data[byteArrayOffset + 7] & 255;
				pos = byteArrayOffset + 12;
			} else {
				pos = byteArrayOffset + 6;
			}
			if (pos + 4 > data.length) {
				return;
			}
			var fmtByte:int = data[pos] & 255;
			var fmt:int = fmtByte & 0x7f;
			var w:int = 1 << (data[pos + 1] & 31);
			var h:int = 1 << (data[pos + 2] & 31);
			pos += 4;
			if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
				return;
			}
			if (fmt == 0 || fmt == 1) {
				// raw BGRA pixels of level 0
				var picture:BitmapData = Stage3DRender.textureFromByteArray(w, h, 0, data, pos);
				if (picture != null) {
					bitmapData = picture;
					width = w;
					height = h;
					Stage3DRender.setTextureMeta(picture, 0, false);
				}
				return;
			}
			if (fmt == 2 || fmt == 4 || fmt == 13) {
				// JPEG-XR+LZMA or compressedAlpha ATF: no decoder in this runtime, say so once
				Stage3DRender.atfUnsupported(fmt);
				return;
			}
			if ((fmtByte & 0x80) != 0) {
				Stage3DRender.atfUnsupported(16);
				return; // cubemap ATF is handled by CubeTexture
			}
			if (fmt == 3 || fmt == 12 || fmt == 5) {
				// raw block-compressed ATF (format 5 = ETC1 colour + ETC1 alpha plane): the levels one after the other,
				// each in GPU format order DXT, PVRTC, ETC1(, ETC2). A level may be left out (length 0: png2atf -n, and
				// tools/atf for a texture larger than the 3DS takes): the first one that is there is the picture, the
				// smaller ones after it are kept with it, and the texture keeps its size for the program
				var gpuFormats:int = version < 3 ? 3 : 4;
				var fullWidth:int = w, fullHeight:int = h;
				var etc:BitmapData = null;
				for (var g:int = 0; ; g++) {
					if (g == gpuFormats) {
						if (w == 1 && h == 1) { return; }
						w = Math.max(1, w >> 1);
						h = Math.max(1, h >> 1);
						g = 0;
					}
					var len:int;
					if (version == 0) {
						if (pos + 3 > data.length) { return; }
						len = ((data[pos] & 255) << 16) | ((data[pos + 1] & 255) << 8) | (data[pos + 2] & 255);
						pos += 3;
					} else {
						if (pos + 4 > data.length) { return; }
						len = ((data[pos] & 255) << 24) | ((data[pos + 1] & 255) << 16) | ((data[pos + 2] & 255) << 8) | (data[pos + 3] & 255);
						pos += 4;
					}
					if (len < 0) { return; }
					if (g == 2 && len > 0) {
						if (pos + len > data.length) { return; }
						if (etc != null) {
							Stage3DRender.addETC1Level(etc, w, h, data, pos, len);
							pos += len;
							continue;
						}
						if (fmt == 5) {
							var etcBlockBytes:int = ((w + 3) >> 2) * ((h + 3) >> 2) * 8;
							if (len >= etcBlockBytes * 2) {
								etc = Stage3DRender.textureFromETC1Alpha(w, h, data, pos);
							} else {
								etc = Stage3DRender.textureFromETC1(w, h, data, pos);
							}
						} else {
							etc = Stage3DRender.textureFromETC1(w, h, data, pos);
						}
						if (etc == null) { return; }
						bitmapData = etc;
						width = fullWidth;
						height = fullHeight;
						Stage3DRender.setTextureMeta(etc, 0, false);
					}
					pos += len;
					if (pos > data.length) { return; }
				}
			}
		}

		override public function dispose():void
		{
			super.dispose();
		}
	}
}
