// flash.display.Shader: a Pixel Bender program (.pbj bytecode + ShaderData parameters/inputs).
package flash.display
{
	import flash.utils.ByteArray;

	public class Shader
	{
		public var data:ShaderData;
		public var precisionHint:String = "full";
		private var _byteCode:ByteArray;

		public function Shader(code:ByteArray = null)
		{
			data = new ShaderData(code);
			_byteCode = code;
		}

		public function get byteCode():ByteArray
		{
			return _byteCode;
		}

		public function set byteCode(code:ByteArray):void
		{
			_byteCode = code;
			data = new ShaderData(code);
		}
	}
}
