// flash.display3D.textures.CubeTexture written in AS3 (tools/as2c/lib): six square faces
// (+X, -X, +Y, -Y, +Z, -Z). Face 0 also backs bitmapData for simple fallbacks.
package flash.display3D.textures
{
	import flash.display.BitmapData;
	import flash.display3D.Stage3DRender;
	import flash.geom.Point;
	import flash.geom.Rectangle;
	import flash.utils.ByteArray;

	public class CubeTexture extends TextureBase
	{
		public var faces:Array = [];
		public var size:int;

		public function CubeTexture(size:int, format:String = "bgra")
		{
			super(size, size, format);
			this.size = size;
		}

		public function uploadFromBitmapData(source:BitmapData, side:uint, miplevel:uint = 0):void
		{
			if (miplevel != 0 || source == null || side > 5) {
				return;
			}
			var copy:BitmapData = faces[side];
			if (copy == null || copy.width != source.width || copy.height != source.height ||
				copy.transparent != source.transparent) {
				copy = source.clone();
				Stage3DRender.texturePremultiply(copy);
				faces[side] = copy;
			} else {
				Stage3DRender.textureUpdate(copy, source);
			}
			Stage3DRender.setTextureMeta(copy, textureGpuFormat(format), false);
			if (side == 0 || bitmapData == null) {
				bitmapData = copy;
			}
			size = source.width;
			width = source.width;
			height = source.height;
		}

		public function uploadFromByteArray(data:ByteArray, byteArrayOffset:uint, side:uint, miplevel:uint = 0):void
		{
			if (miplevel != 0 || data == null || side > 5 || size <= 0) {
				return;
			}
			var code:int = textureFormatCode(format);
			if (code == 3 || code == 4) {
				return;
			}
			var picture:BitmapData = Stage3DRender.textureFromByteArray(size, size, code, data, byteArrayOffset);
			if (picture != null) {
				faces[side] = picture;
				Stage3DRender.setTextureMeta(picture, textureGpuFormat(format), false);
				if (side == 0 || bitmapData == null) {
					bitmapData = picture;
				}
				width = size;
				height = size;
			}
		}

		public function uploadCompressedTextureFromByteArray(data:ByteArray, byteArrayOffset:uint, async:Boolean = false):void
		{
			uploadCubeAtf(data, byteArrayOffset);
			if (async) {
				readySoon();
			}
		}

		private function uploadCubeAtf(data:ByteArray, byteArrayOffset:uint):void
		{
			if (data == null || data.length < byteArrayOffset + 10) {
				return;
			}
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
			var mips:int = data[pos + 3] & 255;
			pos += 4;
			if (w <= 0 || h <= 0 || w != h || w > 2048 || mips <= 0) {
				return;
			}
			if (fmt == 0 || fmt == 1) {
				var faceBytes:int = w * h * 4;
				for (var f0:int = 0; f0 < 6; f0++) {
					if (pos + faceBytes > data.length) { return; }
					var pic0:BitmapData = Stage3DRender.textureFromByteArray(w, h, 0, data, pos);
					if (pic0 != null) {
						/* Adobe ATF cubemaps store faces in [-X,+X,-Y,+Y,-Z,+Z] order; Stage3D uses [+X,-X,+Y,-Y,+Z,-Z]. */
						faces[f0 ^ 1] = pic0;
						Stage3DRender.setTextureMeta(pic0, 0, false);
					}
					pos += faceBytes;
				}
				if (faces[0] != null) {
					bitmapData = faces[0];
					size = w;
					width = w;
					height = h;
				}
				return;
			}
			if (fmt == 3 || fmt == 12 || fmt == 5) {
				var gpuFormats:int = version < 3 ? 3 : 4;
				for (var face:int = 0; face < 6; face++) {
					var mw:int = w;
					var mh:int = h;
					var etc:BitmapData = null;
					for (var m:int = 0; m < mips; m++) {
						for (var g:int = 0; g < gpuFormats; g++) {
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
							if (len < 0 || pos + len > data.length) { return; }
							if (g == 2 && len > 0) {
								if (etc != null) {
									Stage3DRender.addETC1Level(etc, mw, mh, data, pos, len);
								} else {
									if (fmt == 5) {
										var etcBlockBytes:int = ((mw + 3) >> 2) * ((mh + 3) >> 2) * 8;
										etc = len >= etcBlockBytes * 2
											? Stage3DRender.textureFromETC1Alpha(mw, mh, data, pos)
											: Stage3DRender.textureFromETC1(mw, mh, data, pos);
									} else {
										etc = Stage3DRender.textureFromETC1(mw, mh, data, pos);
									}
									if (etc != null) {
										/* Adobe ATF cubemaps store faces in [-X,+X,-Y,+Y,-Z,+Z] order; Stage3D uses [+X,-X,+Y,-Y,+Z,-Z]. */
										faces[face ^ 1] = etc;
										Stage3DRender.setTextureMeta(etc, 0, false);
									}
								}
							}
							pos += len;
						}
						mw = Math.max(1, mw >> 1);
						mh = Math.max(1, mh >> 1);
					}
				}
				if (faces[0] != null) {
					bitmapData = faces[0];
					size = w;
					width = w;
					height = h;
				}
				return;
			}
			Stage3DRender.atfUnsupported(fmt);
		}

		override public function dispose():void
		{
			for (var i:int = 0; i < faces.length; i++) {
				if (faces[i] != null) {
					Stage3DRender.disposeResource(faces[i], 1);
				}
			}
			faces = [];
			super.dispose();
		}
	}
}
