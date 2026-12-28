// flash.display.ShaderJob: runs a Pixel Bender Shader over a Vector.<Number>, ByteArray, or BitmapData
// via the engine's PBJ runtime / AOT-compiled C kernels (flash/pbj.c, tools/as2c/pbj2c.py).
package flash.display
{
	import flash.events.Event;
	import flash.events.EventDispatcher;

	public class ShaderJob extends EventDispatcher
	{
		public var shader:Shader;
		public var target:Object;
		public var width:int;
		public var height:int;
		public var progress:Number = 0;

		public function ShaderJob(shader:Shader = null, target:Object = null, width:int = 0, height:int = 0)
		{
			this.shader = shader;
			this.target = target;
			this.width = width;
			this.height = height;
		}

		public function start(waitForCompletion:Boolean = false):void
		{
			progress = 0;
			if (shader != null && shader.byteCode != null && target != null)
			{
				ShaderJobNative.run(shader.byteCode, shader.data, target, width, height);
			}
			progress = 1;
			if (!waitForCompletion)
			{
				dispatchEvent(new Event(Event.COMPLETE));
			}
		}

		public function cancel():void
		{
		}
	}
}
