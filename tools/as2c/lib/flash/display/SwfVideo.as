// An embedded video of a SWF's timeline (DefineVideoStream) at one of its frames: a placement's ratio is the frame, and
// each frame is a character of its own (tools/swftimeline), as a morph shape's poses are. flash/video_decode.c decodes it.
package flash.display
{
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.media.Video;

	public class SwfVideo extends Video
	{
		private var _c:SwfCharacter;
		private var _frame:int;

		public function SwfVideo(c:SwfCharacter, frame:int)
		{
			super(c.width, c.height);
			_c = c;
			_frame = frame;
		}

		override public function get videoWidth():int { return _c.width; }
		override public function get videoHeight():int { return _c.height; }

		override public function sigOf(h:Number):Number
		{
			return sigBase(h * 0.97 + _c.id * 2.3 + _frame * 7.1);
		}

		override public function contentRect():Array
		{
			return [0, 0, _c.width, _c.height];
		}

		override public function contentBox():Boolean
		{
			boxL = 0;
			boxT = 0;
			boxR = _c.width;
			boxB = _c.height;
			return true;
		}

		override public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			// out of sight: not decoded (Lume keeps a second placement of its video below the stage)
			var cx:Number = m.tx + (_c.width * m.a + _c.height * m.c) * 0.5;
			var cy:Number = m.ty + (_c.width * m.b + _c.height * m.d) * 0.5;
			var rx:Number = (_c.width * Math.abs(m.a) + _c.height * Math.abs(m.c)) * 0.5;
			var ry:Number = (_c.width * Math.abs(m.b) + _c.height * Math.abs(m.d)) * 0.5;
			if (cx + rx <= 0 || cy + ry <= 0 || cx - rx >= target.width || cy - ry >= target.height)
				return;
			var bd:BitmapData = NativePicture.video(SwfTimeline.folderOf(_c.id) + (_c.id & 0xFFFF) + ".vid", _frame);
			if (bd == null)
				return;
			// its pictures are as large as the screen shows them, the video is as large as the SWF says
			var sx:Number = _c.width / bd.width, sy:Number = _c.height / bd.height;
			var mx:Matrix = DisplayObject._scratchMx;
			mx.a = m.a * sx;
			mx.b = m.b * sx;
			mx.c = m.c * sy;
			mx.d = m.d * sy;
			mx.tx = m.tx;
			mx.ty = m.ty;
			target.draw(bd, mx, ct, drawBlend(), null, true);
		}
	}
}
