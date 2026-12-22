// the dynamic class of T_UndefinedCall: an undeclared name is this object's property when it has one
package {
	import flash.display.Sprite;

	public dynamic class UndefinedDynamicSprite extends Sprite {
		public function put(v:int):void { angleOf = v; }
		public function take():* { return angleOf; }
	}
}
