// flash.display3D.IndexBuffer3D written in AS3 (tools/as2c/lib): the triangle list's vertex
// numbers, uploaded by uploadFromVector / uploadFromByteArray. Read in flash/stage3d_render.c.
package flash.display3D
{
	import flash.utils.ByteArray;

	public class IndexBuffer3D
	{
		public var data:ByteArray;
		public var numIndices:int;

		public function IndexBuffer3D(numIndices:int, bufferUsage:String = "staticDraw")
		{
			this.numIndices = numIndices;
			data = new ByteArray();
			data.length = numIndices * 2;
			Stage3DRender.bufferMade(data, bufferUsage == Context3DBufferUsage.DYNAMIC_DRAW);
		}

		public function uploadFromVector(source:Vector.<uint>, startOffset:int, count:int):void
		{
			Stage3DRender.copyIndices(data, startOffset, source, count);
		}

		public function uploadFromByteArray(source:ByteArray, byteArrayOffset:uint, startOffset:int, count:int):void
		{
			Stage3DRender.copyIndexBytes(data, startOffset, source, byteArrayOffset, count);
		}

		public function dispose():void
		{
			if (data != null) {
				Stage3DRender.disposeResource(data, 0);
			}
			data = null;
		}
	}
}
