// flash.display3D.Program3D written in AS3 (tools/as2c/lib): the uploaded AGAL bytecode of a
// vertex and a fragment program. The interpreter is flash/stage3d_render.c.
package flash.display3D
{
	import flash.utils.ByteArray;

	public class Program3D
	{
		public var vertexCode:ByteArray;
		public var fragmentCode:ByteArray;
		private var _sampled:Object = {}; // the fragment code with other sampler states, by those states (Context3D.setSamplerStateAt)

		public function upload(vertexProgram:ByteArray, fragmentProgram:ByteArray):void
		{
			// the bytes are kept as they are: a program is uploaded once and not written after
			vertexCode = vertexProgram;
			fragmentCode = fragmentProgram;
			_sampled = {};
		}

		// states: for each sampler its wrap, mip and filter as AGAL's bits (bits 20 to 31), -1: the program's own. fixed: this one was
		// set after the program, so it goes before the program's; the others only where the program says "ignoresampler"
		public function sampledCode(states:Array, fixed:Array):ByteArray
		{
			if (fragmentCode == null)
				return null;
			var key:String = states.join() + "/" + fixed.join();
			var code:ByteArray = _sampled[key];
			if (code != null)
				return code;
			code = new ByteArray();
			code.writeBytes(fragmentCode);
			for (var at:uint = 7; at + 24 <= code.length; at += 24) { // (an instruction is 24 bytes: the opcode, then its registers)
				var i:int = code[at + 16];
				if (code[at] != 40 || i >= states.length || states[i] < 0) // 40: tex
					continue;
				if (fixed[i] || (code[at + 22] & 4) != 0) {
					code[at + 22] = (code[at + 22] & 15) | ((states[i] >> 16) & 0xF0);
					code[at + 23] = states[i] >> 24;
				}
			}
			_sampled[key] = code;
			return code;
		}

		public function dispose():void
		{
			vertexCode = null;
			fragmentCode = null;
		}
	}
}
