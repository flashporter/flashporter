// flash.display.Bitmap written in AS3 (tools/as2c/lib): a DisplayObject that shows a BitmapData
// (the engine's C BitmapData, drawn with BitmapData.draw: the GPU path on the 3DS).
// `new EmbeddedImage()` gives one of these when the program has this class (as3rt.c Embed_object).
package flash.display
{
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;

	public class Bitmap extends DisplayObject
	{
		public var bitmapData:BitmapData;
		public var pixelSnapping:String;
		public var smoothing:Boolean;

		public function Bitmap(bitmapData:BitmapData = null, pixelSnapping:String = "auto", smoothing:Boolean = false)
		{
			super();
			this.bitmapData = bitmapData;
			this.pixelSnapping = pixelSnapping;
			this.smoothing = smoothing;
			if (bitmapData != null)
				GraphicsRaster.stageBitmap(bitmapData);
		}

		override public function contentRect():Array
		{
			return bitmapData == null ? null : [0, 0, bitmapData.width, bitmapData.height];
		}

		// contentRect without its Array (bounds are asked every frame; audit SINIR_METIN_SES, 2026-11-26)
		override public function contentBox():Boolean
		{
			if (bitmapData == null)
				return false;
			boxL = 0;
			boxT = 0;
			boxR = bitmapData.width;
			boxB = bitmapData.height;
			return true;
		}

		override public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			if (bitmapData == null)
				return;
			target.draw(bitmapData, m, ct, drawBlend(), null, smoothing);
		}
	}
}
