// flash.media.Video: a display object that shows a Camera (its size: 320 x 240, or as it was made or set; the picture fills it).
// ADAPTATION: no NetStream gives pictures here, so a Video with one draws nothing, as one with nothing attached does in Flash.
package flash.media
{
	import flash.display.BitmapData;
	import flash.display.DisplayObject;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;

	public class Video extends DisplayObject
	{
		public var deblocking:int = 0; // kept only: it is for compressed pictures
		public var smoothing:Boolean = false;
		private var _width:int;
		private var _height:int;
		private var _camera:Object; // a Camera (not named: a SWF's own videos (SwfVideo) would bring the class into every game)
		private var _shown:BitmapData; // the camera's picture as it was drawn last; it stays when the camera goes, until clear()

		public function Video(width:int = 320, height:int = 240)
		{
			super();
			_width = width > 0 ? width : 320;
			_height = height > 0 ? height : 240;
		}

		// of the camera's picture, 0 while there is none
		public function get videoWidth():int { return _shown != null ? _shown.width : 0; }
		public function get videoHeight():int { return _shown != null ? _shown.height : 0; }

		public function attachNetStream(netStream:Object):void {}

		// null: the last picture stays
		public function attachCamera(camera:Object):void
		{
			if (_camera != null && camera == null && _shown != null)
				_shown = _shown.clone();
			_camera = camera;
			look();
		}

		public function clear():void { _shown = null; }

		private function look():void
		{
			if (_camera == null)
				return;
			var p:BitmapData = _camera.picture();
			if (p != null)
				_shown = p;
		}

		override public function contentRect():Array
		{
			return [0, 0, _width, _height];
		}

		override public function contentBox():Boolean
		{
			boxL = 0;
			boxT = 0;
			boxR = _width;
			boxB = _height;
			return true;
		}

		override public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			look();
			if (_shown == null)
				return;
			var own:Matrix = new Matrix(_width / _shown.width, 0, 0, _height / _shown.height);
			own.concat(m);
			target.draw(_shown, own, ct, drawBlend(), null, smoothing);
		}

		override public function sigOf(h:Number):Number
		{
			look();
			if (_shown != null)
				h = (h * 0.97 + NativePicture.serial(_shown) * 1.61803) * 0.97 + NativePicture.gen(_shown) * 1.13 + (smoothing ? 17.0 : 0.0);
			return sigBase(h);
		}
	}
}
