// flash.display3D.textures.RectangleTexture: a texture of any size, without smaller levels (Context3D.createRectangleTexture).
package flash.display3D.textures
{
	import flash.display.BitmapData;
	import flash.utils.ByteArray;

	public final class RectangleTexture extends Texture
	{
		public function RectangleTexture(width:int, height:int, format:String = "bgra")
		{
			super(width, height, format);
		}

		override public function uploadFromBitmapData(source:BitmapData, miplevel:uint = 0):void
		{
			super.uploadFromBitmapData(source, 0);
		}

		override public function uploadFromByteArray(data:ByteArray, byteArrayOffset:uint, miplevel:uint = 0):void
		{
			super.uploadFromByteArray(data, byteArrayOffset, 0);
		}
	}
}
