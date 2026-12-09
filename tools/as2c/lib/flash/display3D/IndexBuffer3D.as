// flash.display3D.IndexBuffer3D written in AS3 (tools/as2c/lib): the triangle list's vertex
// numbers, uploaded by uploadFromVector / uploadFromByteArray. Read in flash/stage3d_render.c.
package flash.display3D
{
	import flash.utils.ByteArray;

	public class IndexBuffer3D
	{
		public var data:Vector.<uint>;
		public var numIndices:int;

		public function IndexBuffer3D(numIndices:int)
		{
			this.numIndices = numIndices;
			data = new Vector.<uint>(numIndices);
		}

		public function uploadFromVector(source:Vector.<uint>, startOffset:int, count:int):void
		{
			for (var i:int = 0; i < count; i++) {
				data[startOffset + i] = source[i];
			}
		}

		public function uploadFromByteArray(source:ByteArray, byteArrayOffset:uint, startOffset:int, count:int):void
		{
			var was:uint = source.position;
			source.position = byteArrayOffset;
			for (var i:int = 0; i < count; i++) {
				data[startOffset + i] = source.readUnsignedInt();
			}
			source.position = was;
		}

		public function dispose():void
		{
			data = null;
		}
	}
}
