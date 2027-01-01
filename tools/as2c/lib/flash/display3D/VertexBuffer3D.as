// flash.display3D.VertexBuffer3D written in AS3 (tools/as2c/lib): a flat Vector.<Number> of
// data32PerVertex floats a vertex, uploaded by uploadFromVector / uploadFromByteArray. The
// rasterizer reads it in flash/stage3d_render.c.
package flash.display3D
{
	import flash.utils.ByteArray;

	public class VertexBuffer3D
	{
		public var data:ByteArray;
		public var numVertices:int;
		public var data32PerVertex:int;

		public function VertexBuffer3D(numVertices:int, data32PerVertex:int, bufferUsage:String = "staticDraw")
		{
			this.numVertices = numVertices;
			this.data32PerVertex = data32PerVertex;
			data = new ByteArray();
			data.length = numVertices * data32PerVertex * 4;
			Stage3DRender.bufferMade(data, bufferUsage == Context3DBufferUsage.DYNAMIC_DRAW);
		}

		public function uploadFromVector(source:Vector.<Number>, startVertex:int, numVertices:int):void
		{
			Stage3DRender.copyFloats(data, startVertex * data32PerVertex, source, numVertices * data32PerVertex);
		}

		public function uploadFromByteArray(source:ByteArray, byteArrayOffset:uint, startVertex:int, numVertices:int):void
		{
			Stage3DRender.copyFloatBytes(data, startVertex * data32PerVertex, source, byteArrayOffset, numVertices * data32PerVertex);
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
