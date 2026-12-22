package
{
	// 2026-12-16, found by reading the translator (no game showed it yet; audit CODE_REVIEW_TOOLS_B 2026-12-08,
	// model.py:282): a subclass's PRIVATE method of the name of an ancestor's public one. In AS3 it is another
	// member (the class's private namespace) and does not override the public one, but the translator counted it
	// as the override and put it in the public method's slot, so a call through the base type ran the child's
	// private method. T_PrivateMethod is the other way round (a private ancestor method).
	public class T_PrivateNotOverride
	{
		public static function run():void
		{
			var b:PO_Base = new PO_Child();
			trace(b.f(), b.g());
			var c:PO_Child = new PO_Child();
			trace(c.f(), c.g());
			trace(new PO_Base().f());
			// 2026-12-22, Samorost 1: the class's own code calls its private one, also when another subclass overrides
			// the public one (each level's scene was drawn at half its size: Scene.updateParalax, empty, ran instead)
			var level:PO_Level = new PO_Level();
			var scene:PO_Scene = level;
			trace(level.frame());
			trace(scene.update(3), "|", new PO_Start().update(4), "|", level.kept()(5));
		}
	}
}
