package
{
	import flash.display.Sprite;
	import flash.events.Event;
	import flash.geom.Matrix;
	import flash.text.TextField;

	public class DetachedTransform extends Sprite
	{
		public function DetachedTransform()
		{
			if (stage)
			{
				probe();
			}
			else
			{
				addEventListener(Event.ADDED_TO_STAGE, probe);
			}
		}

		private function probe(event:Event = null):void
		{
			var saved:String = stage.quality;
			for each (var q:String in ["low", "medium", "high", "best", "8x8", "16x16"])
			{
				stage.quality = q;
				var field:TextField = new TextField();
				field.transform.matrix = new Matrix(1.5, -0.5, 0.75, 2, 7.15, -3.65);
				trace(q, field.transform.concatenatedMatrix, stage.transform.concatenatedMatrix);
				var fractional:Sprite = new Sprite();
				fractional.transform.matrix = new Matrix(1.123456789, 0, 0, 1, -0.049, 0.075);
				trace("fractional", fractional.transform.concatenatedMatrix);
				var holder:Sprite = new Sprite();
				holder.x = 11;
				holder.addChild(field);
				trace("group", field.transform.concatenatedMatrix);
			}
			stage.quality = "low";
			var group:Sprite = new Sprite();
			var leaf:Sprite = new Sprite();
			group.addChild(leaf);
			stage.quality = "high";
			trace("detached", leaf.transform.concatenatedMatrix.a);
			addChild(group);
			trace("attached", leaf.transform.concatenatedMatrix.a);
			stage.quality = "medium";
			removeChild(group);
			stage.quality = "16x16";
			trace("removed group", leaf.transform.concatenatedMatrix.a);
			group.removeChild(leaf);
			trace("removed leaf", leaf.transform.concatenatedMatrix.a);
			stage.quality = saved;
		}
	}
}
