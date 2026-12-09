// flash.display3D.VertexBuffer3D written in AS3 (tools/as2c/lib): a flat Vector.<Number> of
// data32PerVertex floats a vertex, uploaded by uploadFromVector / uploadFromByteArray. The
// rasterizer reads it in flash/stage3d_render.c.
package flash.display3D
{
	import flash.utils.ByteArray;

	public class VertexBuffer3D
	{
		public var data:Vector.<Number>;
		public var numVertices:int;
		public var data32PerVertex:int;

		public function VertexBuffer3D(numVertices:int, data32PerVertex:int)
		{
			this.numVertices = numVertices;
			this.data32PerVertex = data32PerVertex;
			data = new Vector.<Number>(numVertices * data32PerVertex);
		}

		public function uploadFromVector(source:Vector.<Number>, startVertex:int, numVertices:int):void
		{
			var at:int = startVertex * data32PerVertex;
			var n:int = numVertices * data32PerVertex;
			for (var i:int = 0; i < n; i++) {
				data[at + i] = source[i];
			}
		}

		public function uploadFromByteArray(source:ByteArray, byteArrayOffset:uint, startVertex:int, numVertices:int):void
		{
			var was:uint = source.position;
			source.position = byteArrayOffset;
			var at:int = startVertex * data32PerVertex;
			var n:int = numVertices * data32PerVertex;
			for (var i:int = 0; i < n; i++) {
				data[at + i] = source.readFloat();
			}
			source.position = was;
		}

		public function dispose():void
		{
			data = null;
		}
	}
}
