// flash.display.GraphicsTrianglePath: textured triangles for Graphics.drawGraphicsData.
package flash.display
{
	public class GraphicsTrianglePath implements IGraphicsData
	{
		public var indices:Vector.<int>;
		public var vertices:Vector.<Number>;
		public var uvtData:Vector.<Number>;
		public var culling:String;

		public function GraphicsTrianglePath(indices:Vector.<int> = null, vertices:Vector.<Number> = null,
		                                    uvtData:Vector.<Number> = null, culling:String = "none")
		{
			this.indices = indices;
			this.vertices = vertices;
			this.uvtData = uvtData;
			this.culling = culling;
		}
	}
}
