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
		/* index in stage.stage3Ds (0..3); the 3DS hardware path accelerates slot 0 */
		public var index:int = 0;

		public function Stage3D(slot:int = 0)
		{
			super();
			index = slot;
		}

		private static var asked:Vector.<Stage3D> = null; // the slots whose context comes with the next frame

		// The context is made and "context3DCreate" sent before the next frame, as Flash Player (its render thread
		// makes it): a program adds listeners after the call (Samorost 1: `new Starling(..)` asks, and the listener for
		// Starling's own "rootCreated" is added after it).
		public function requestContext3D(renderMode:String = null, profile:String = null):void
		{
			if (context3D != null) {
				return; // Flash: a call after the context exists has no effect
			}
			if (asked == null) {
				asked = new Vector.<Stage3D>();
			}
			if (asked.indexOf(this) < 0) {
				asked.push(this);
			}
		}

		// Stage.enterFrame, before the frame
		internal static function makeAsked():void
		{
			var slots:Vector.<Stage3D> = asked;
			asked = null; // (a listener may ask for another)
			for each (var slot:Stage3D in slots) {
				slot.context3D = new Context3D(slot);
				slot.dispatchEvent(new Event("context3DCreate"));
			}
		}

		internal static function get waiting():Boolean
		{
			return asked != null;
		}

		// the profiles the device can give (Flash: a subset of the requested ones)
		public function requestContext3DMatchingProfiles(profiles:Vector.<String>):void
		{
			requestContext3D(null, null);
		}
	}
}
