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
			// Compressed cube ATF (DXT/PVRTC/ETC1) has no decoder in this runtime yet: report
			// the unsupported format once instead of silently drawing nothing.
			if (data != null && data.length >= byteArrayOffset + 12 &&
				data[byteArrayOffset] == 65 && data[byteArrayOffset + 1] == 84 && data[byteArrayOffset + 2] == 70) {
				var pos:int = byteArrayOffset + (data[byteArrayOffset + 6] == 255 ? 12 : 6);
				if (pos < data.length) {
					Stage3DRender.atfUnsupported(data[pos] & 127);
				}
			}
			if (async) {
				readySoon();
			}
		}

		override public function dispose():void
		{
			faces = [];
			super.dispose();
		}
	}
}
