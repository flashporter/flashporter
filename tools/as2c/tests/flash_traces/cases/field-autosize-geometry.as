package
{
	import flash.display.Sprite;
	import flash.geom.Matrix;
	import flash.geom.Rectangle;
	import flash.text.TextField;
	import flash.text.TextFormat;

	public class FieldAutosizeGeometry extends Sprite
	{
		public function FieldAutosizeGeometry()
		{
			for each (var alignment:String in ["center", "right"])
			{
				for each (var matrix:Matrix in [new Matrix(), new Matrix(0, 1, -1, 0), new Matrix(1, 0.5, 0.5, 2)])
				{
					var field:TextField = new TextField();
					field.embedFonts = true;
					field.defaultTextFormat = new TextFormat("Probe", 20);
					field.text = "aaa";
					field.width = 100;
					field.transform.matrix = matrix;
					field.x = 30;
					field.y = 20;
					field.autoSize = alignment;
					report(field);
					field.text = "aaaaa";
					report(field);
				}
			}
		}

		private function report(field:TextField):void
		{
			var width:Number = field.width;
			var box:Rectangle = field.getBounds(field);
			var glyph:Rectangle = field.getCharBoundaries(0);
			trace(field.autoSize, field.x, field.y, width, field.transform.matrix.tx, field.transform.matrix.ty,
				box.x, Math.round(box.width * 20), glyph.x, field.getCharIndexAtPoint(4, 4), field.transform.pixelBounds);
		}
	}
}
