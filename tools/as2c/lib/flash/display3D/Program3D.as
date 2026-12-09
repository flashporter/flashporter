// flash.display3D.Program3D written in AS3 (tools/as2c/lib): the uploaded AGAL bytecode of a
// vertex and a fragment program. The interpreter is flash/stage3d_render.c.
package flash.display3D
{
	import flash.utils.ByteArray;

	public class Program3D
	{
		public var vertexCode:ByteArray;
		public var fragmentCode:ByteArray;

		public function upload(vertexProgram:ByteArray, fragmentProgram:ByteArray):void
		{
			// the bytes are kept as they are: a program is uploaded once and not written after
			vertexCode = vertexProgram;
			fragmentCode = fragmentProgram;
		}

		public function dispose():void
		{
			vertexCode = null;
			fragmentCode = null;
		}
	}
}
