package {
	import flash.display.Sprite;
	import flash.events.Event;

	public class DocProbe extends Sprite {
		public var addedToStage:int = 0;
		public var childEvents:int = 0;

		public function DocProbe() {
			trace("constructor", stage != null);
			addEventListener(Event.ADDED_TO_STAGE, onStage);
			var kid:Sprite = new Sprite();
			kid.addEventListener(Event.ADDED_TO_STAGE, onKid);
			addChild(kid);
		}

		private function onStage(e:Event):void {
			addedToStage++;
			trace("document on stage", stage != null, e.target == this);
		}

		private function onKid(e:Event):void {
			childEvents++;
		}
	}
}
