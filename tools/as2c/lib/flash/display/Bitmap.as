// flash.display.Bitmap written in AS3 (tools/as2c/lib): a DisplayObject that shows a BitmapData
// (the engine's C BitmapData, drawn with BitmapData.draw: the GPU path on the 3DS).
// `new EmbeddedImage()` gives one of these when the program has this class (as3rt.c Embed_object).
package flash.display
{
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;

	public class Bitmap extends DisplayObject
	{
		private var _bitmapData:BitmapData;
		public var pixelSnapping:String;
		public var smoothing:Boolean;

		public function Bitmap(bitmapData:BitmapData = null, pixelSnapping:String = "auto", smoothing:Boolean = false)
		{
			super();
			_bitmapData = bitmapData;
			this.pixelSnapping = pixelSnapping;
			this.smoothing = smoothing;
			if (bitmapData != null)
				GraphicsRaster.stageBitmap(bitmapData);
		}

		public function get bitmapData():BitmapData { return _bitmapData; }

		// Flash: a picture that is set, also the same one again, takes smoothing off (OpenFL's test_smoothing, which Adobe AIR
		// runs as well); a game that wants it sets it after
		public function set bitmapData(value:BitmapData):void
		{
			if (_bitmapData !== value)
				bitmapSourceChanged();
			_bitmapData = value;
			smoothing = false;
		}

		override public function contentRect():Array
		{
			GraphicsRaster.measured(_bitmapData);
			return _bitmapData == null ? null : [0, 0, _bitmapData.width, _bitmapData.height];
		}

		// contentRect without its Array (bounds are asked every frame; audit SINIR_METIN_SES, 2026-11-26)
		override public function contentBox():Boolean
		{
			if (_bitmapData == null)
				return false;
			GraphicsRaster.measured(_bitmapData);
			boxL = 0;
			boxT = 0;
			boxR = _bitmapData.width;
			boxB = _bitmapData.height;
			return true;
		}

		// (a mask is its whole box, whatever its pixels are: DisplayObject.asMask)
		override public function solidRect():Array
		{
			return contentRect();
		}

		override public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			if (_bitmapData == null)
				return;
			if (asMask) {
				Graphics.boxOnto(target, _bitmapData.width, _bitmapData.height, m);
				return;
			}
			target.draw(_bitmapData, m, ct, drawBlend(), null, smoothing);
		}

		// a picture while its BitmapData's pixels stay the same (NativePicture.gen changes on every write)
		// and it is the same one: another picture can have been written as often (T_KeptPicture)
		override public function sigOf(h:Number):Number
		{
			if (_bitmapData != null)
				h = (h * 0.97 + NativePicture.serial(_bitmapData) * 1.61803) * 0.97 + NativePicture.gen(_bitmapData) * 1.13 + _bitmapData.width * 3.7 +
					_bitmapData.height * 5.3 + (smoothing ? 17.0 : 0.0);
			return sigBase(h);
		}
	}
}
