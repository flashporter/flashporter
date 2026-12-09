// flash.display.Stage3D written in AS3 (tools/as2c/lib): one 3D context slot of the Stage
// (stage.stage3Ds[0]). The context is made by requestContext3D; the software reference of the
// renderer is flash/stage3d_render.c (Context3D).
package flash.display
{
	import flash.display3D.Context3D;
	import flash.events.Event;
	import flash.events.EventDispatcher;

	public class Stage3D extends EventDispatcher
	{
		public var context3D:Context3D;
		public var x:Number = 0;
		public var y:Number = 0;
		public var visible:Boolean = true;

		public function Stage3D()
		{
			super();
		}

		// ADAPTATION: the context is made and "context3DCreate" sent during the call. Flash Player
		// makes it on its render thread and sends the event later; the software reference has none,
		// and Starling only waits for the event.
		public function requestContext3D(renderMode:String = null, profile:String = null):void
		{
			if (context3D != null) {
				return; // Flash: a call after the context exists has no effect
			}
			context3D = new Context3D(this);
			dispatchEvent(new Event("context3DCreate"));
		}

		// the profiles the device can give (Flash: a subset of the requested ones)
		public function requestContext3DMatchingProfiles(profiles:Vector.<String>):void
		{
			requestContext3D(null, null);
		}
	}
}
