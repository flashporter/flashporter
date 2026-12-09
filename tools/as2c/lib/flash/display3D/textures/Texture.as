// flash.display3D.textures.Texture written in AS3 (tools/as2c/lib): a picture the fragment
// program samples (AGAL `tex`). The software reference keeps the uploaded BitmapData and samples
// it in flash/stage3d_render.c (nearest / linear, clamp / repeat).
package flash.display3D.textures
{
	import flash.display.BitmapData;
	import flash.utils.ByteArray;

	public class Texture
	{
		public var bitmapData:BitmapData;
		public var width:int;
		public var height:int;
		public var format:String;

		public function Texture(width:int, height:int, format:String = "bgra")
		{
			this.width = width;
			this.height = height;
			this.format = format;
		}

		public function uploadFromBitmapData(source:BitmapData, miplevel:uint = 0):void
		{
			if (miplevel != 0 || source == null) {
				return;
			}
			// a copy, as Flash's upload is: the texture does not follow later writes to the source
			bitmapData = source.clone();
			width = source.width;
			height = source.height;
		}

		public function uploadFromByteArray(data:ByteArray, byteArrayOffset:uint, miplevel:uint = 0):void
		{
			// accepted and not drawn (milestone 1: uploadFromBitmapData only)
		}

		public function uploadCompressedTextureFromByteArray(data:ByteArray, byteArrayOffset:uint, async:Boolean = false):void
		{
			// accepted and not drawn: ATF / DXT is a later step (milestone 1)
		}

		public function dispose():void
		{
			bitmapData = null;
		}
	}
}
