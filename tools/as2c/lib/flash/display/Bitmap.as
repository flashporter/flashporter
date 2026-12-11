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

		override public function renderContent(target:BitmapData, m:Array, ct:Array):void
		{
			if (bitmapData == null)
				return;
			var plain:Boolean = ct[0] == 1 && ct[1] == 1 && ct[2] == 1 && ct[3] == 1 && ct[4] == 0 && ct[5] == 0 && ct[6] == 0 && ct[7] == 0;
			var mx:Matrix = new Matrix(m[0], m[1], m[2], m[3], m[4], m[5]);
			if (plain)
				target.draw(bitmapData, mx, null, drawBlend(), null, smoothing);
			else
				target.draw(bitmapData, mx, new ColorTransform(ct[0], ct[1], ct[2], ct[3], ct[4], ct[5], ct[6], ct[7]), drawBlend(), null, smoothing);
		}
	}
}
