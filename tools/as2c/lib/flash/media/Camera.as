// flash.media.Camera: the console's cameras, "Outer" (the right one of the two outside) and "Inner" (flash/capture.c). One is open at a
// time, from the moment a Video, a drawToBitmapData or a videoFrame listener wants its pictures; the console's camera light shows it.
// ADAPTATION: nobody is asked for permission, there is no such window: the status event says "Camera.Unmuted" and muted is false.
// The values for sending (setQuality, setKeyFrameInterval, setLoopback) are kept only: there is no NetStream to publish to.
package flash.media
{
	import flash.display.BitmapData;
	import flash.events.ActivityEvent;
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.events.StatusEvent;
	import flash.geom.Matrix;
	import flash.geom.Rectangle;
	import flash.utils.ByteArray;
	import flash.utils.TimerQueue;
	import flash.utils.getTimer;

	public final class Camera extends EventDispatcher
	{
		private static const NAMES:Array = ["Outer", "Inner"];
		private static var _all:Array = [];
		private static var _open:Camera; // the one that has the device

		private var _index:int;
		private var _width:int = 160;
		private var _height:int = 120;
		private var _fps:Number = 15;
		private var _picture:BitmapData;     // the newest picture
		private var _poll:uint = 0;
		private var _asked:Boolean = false;  // "Camera.Unmuted" was told
		private var _wanted:int = -1;        // when somebody last asked for a picture (getTimer)
		private var _count:int = 0;          // pictures since _countFrom
		private var _countFrom:int = 0;
		private var _currentFPS:Number = 0;
		private var _bandwidth:int = 16384;
		private var _quality:int = 0;
		private var _keyFrameInterval:int = 15;
		private var _loopback:Boolean = false;
		private var _motionLevel:int = 50;
		private var _motionTimeout:int = 2000;
		private var _activity:Number = -1;
		private var _moving:Boolean = false;
		private var _movedAt:int = 0;
		private var _seen:Vector.<int>;      // a few of the last picture's points, for the activity

		// (Camera.getCamera makes them)
		public function Camera(index:int = 0)
		{
			super();
			_index = index;
		}

		public static function get isSupported():Boolean { return NativeCapture.cameras() > 0; }
		public static function get names():Array { return NAMES.slice(0, NativeCapture.cameras()); }

		// name: the place in names, as a String. The same camera is the same object
		public static function getCamera(name:String = null):Camera
		{
			var i:int = name == null ? 0 : int(name);
			if (i < 0 || i >= NativeCapture.cameras() || name != null && String(i) != name)
				return null;
			if (_all[i] == null)
				_all[i] = new Camera(i);
			return _all[i];
		}

		public function get index():int { return _index; }
		public function get name():String { return NAMES[_index]; }
		public function get muted():Boolean { return false; }
		public function get width():int { return _width; }
		public function get height():int { return _height; }
		public function get fps():Number { return _fps; }
		public function get currentFPS():Number { return _open == this ? _currentFPS : 0; }
		public function get activityLevel():Number { return _activity; }
		public function get bandwidth():int { return _bandwidth; }
		public function get quality():int { return _quality; }
		public function get keyFrameInterval():int { return _keyFrameInterval; }
		public function get loopback():Boolean { return _loopback; }
		public function get motionLevel():int { return _motionLevel; }
		public function get motionTimeout():int { return _motionTimeout; }

		// the nearest of the sizes the camera has, never a smaller one while there is a larger. ADAPTATION: favorArea false (the
		// frame rate before the size) changes nothing: every size has every rate
		public function setMode(width:int, height:int, fps:Number, favorArea:Boolean = true):void
		{
			var size:int = NativeCapture.nearest(width, height);
			_width = size >> 16;
			_height = size & 0xFFFF;
			_fps = Math.max(1, Math.min(30, fps));
			_picture = null;
			_seen = null;
			if (_open == this)
				start();
		}

		public function setQuality(bandwidth:int, quality:int):void { _bandwidth = bandwidth; _quality = quality; }
		public function setKeyFrameInterval(keyFrameInterval:int):void { _keyFrameInterval = keyFrameInterval; }
		public function setLoopback(compress:Boolean = false):void { _loopback = compress; }
		public function setCursor(value:Boolean):void {}
		public function setMotionLevel(motionLevel:int, timeout:int = 2000):void { _motionLevel = motionLevel; _motionTimeout = timeout; }

		// the newest picture, null before the first. Whoever shows it asks at every frame: the camera is closed when nobody does any more
		public function picture():BitmapData
		{
			_wanted = getTimer();
			if (_open != this)
				start();
			return _picture;
		}

		override public function addEventListener(type:String, listener:Function, useCapture:Boolean = false, priority:int = 0, useWeakReference:Boolean = false):void
		{
			super.addEventListener(type, listener, useCapture, priority, useWeakReference);
			if (type == Event.VIDEO_FRAME)
				picture();
		}

		private function start():void
		{
			if (_open != null)
				_open.stop();
			if (!NativeCapture.openCamera(_index, _width, _height, Math.round(_fps)))
				return;
			_open = this;
			_countFrom = getTimer();
			_count = 0;
			var self:Camera = this;
			_poll = TimerQueue.add(function():void { self.poll(); }, 0, [], true);
		}

		private function stop():void
		{
			if (_open != this)
				return;
			TimerQueue.remove(_poll);
			NativeCapture.closeCamera();
			_open = null;
			_currentFPS = 0;
		}

		private function poll():void
		{
			var now:int = getTimer();
			if (!_asked) {
				_asked = true;
				dispatchEvent(new StatusEvent(StatusEvent.STATUS, false, false, "Camera.Unmuted", "status"));
			}
			if (hasEventListener(Event.VIDEO_FRAME) || hasEventListener(ActivityEvent.ACTIVITY))
				_wanted = now;
			if (now - _wanted > 1000) {
				stop();
				return;
			}
			if (_picture == null)
				_picture = new BitmapData(_width, _height, false, 0);
			if (!NativeCapture.picture(_picture))
				return;
			_count++;
			if (now - _countFrom >= 1000) {
				_currentFPS = _count * 1000 / (now - _countFrom);
				_countFrom = now;
				_count = 0;
			}
			look(now);
			dispatchEvent(new Event(Event.VIDEO_FRAME));
		}

		// how much is different from the last picture, 0 to 100, at 8 x 6 points
		private function look(now:int):void
		{
			var at:int = 0, sum:int = 0, first:Boolean = _seen == null;
			if (first)
				_seen = new Vector.<int>(48);
			for (var y:int = 0; y < 6; y++)
				for (var x:int = 0; x < 8; x++) {
					var c:uint = _picture.getPixel((x * 2 + 1) * _width / 16, (y * 2 + 1) * _height / 12);
					var light:int = (c >> 16) + 2 * (c >> 8 & 255) + (c & 255) >> 2;
					sum += Math.abs(light - _seen[at]);
					_seen[at++] = light;
				}
			_activity = first ? 0 : Math.min(100, sum * 2 / 48);
			if (_activity >= _motionLevel) {
				_movedAt = now;
				if (!_moving) {
					_moving = true;
					dispatchEvent(new ActivityEvent(ActivityEvent.ACTIVITY, false, false, true));
				}
			} else if (_moving && now - _movedAt >= _motionTimeout) {
				_moving = false;
				dispatchEvent(new ActivityEvent(ActivityEvent.ACTIVITY, false, false, false));
			}
		}

		// the newest picture over the whole of the destination
		public function drawToBitmapData(destination:BitmapData):void
		{
			var p:BitmapData = picture();
			if (p != null)
				destination.draw(p, new Matrix(destination.width / p.width, 0, 0, destination.height / p.height));
		}

		private static function pixels(p:BitmapData, rect:Rectangle):Vector.<uint>
		{
			var r:Rectangle = rect.intersection(p.rect), out:Vector.<uint> = new Vector.<uint>();
			for (var y:int = r.y; y < r.bottom; y++)
				for (var x:int = r.x; x < r.right; x++)
					out.push(p.getPixel32(x, y));
			return out;
		}

		// its pixels, 32 bits each, as BitmapData's own methods give them
		public function copyToByteArray(rect:Rectangle, destination:ByteArray):void
		{
			var p:BitmapData = picture();
			if (p == null)
				return;
			var from:Vector.<uint> = pixels(p, rect);
			destination.position = 0;
			for (var i:int = 0; i < from.length; i++)
				destination.writeUnsignedInt(from[i]);
			destination.position = 0;
		}

		public function copyToVector(rect:Rectangle, destination:Vector.<uint>):void
		{
			var p:BitmapData = picture();
			if (p == null)
				return;
			var from:Vector.<uint> = pixels(p, rect);
			for (var i:int = 0; i < from.length; i++)
				destination[i] = from[i];
		}
	}
}
