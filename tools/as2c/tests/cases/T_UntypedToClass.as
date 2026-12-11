package
{
	// A value of no type (*, Object, a property read by name) put where a class is expected is checked, as
	// in Flash (TypeError #1034). The C code cast it without a look: Level Up! read its save (a plain Object)
	// into a SavData variable, its typed reads found other memory and its "Load" did nothing (2026-12-11).
	// The check is in the PC build and the tests only (as3rt.h AS3_ANY_TO): a game's 3DS build casts as before.
	public class T_UntypedToClass
	{
		private static var kept:T_UntypedToClassData;

		public static function run():void
		{
			var right:* = new T_UntypedToClassData();
			var d:T_UntypedToClassData = right;
			trace(d.gems);
			var nothing:* = null;
			d = nothing;
			trace(d == null);
			var plain:Object = {gems: 3};
			try {
				d = plain.self;
				trace("undefined:", d == null);
				d = plain["gems"];
				trace("no error");
			} catch (e:TypeError) {
				trace(e.errorID);
			}
			var holder:Object = {main: {gems: 4}};
			try {
				kept = holder.main;
				trace("no error");
			} catch (e2:TypeError) {
				trace(e2.errorID);
			}
			// a subclass passes
			var sub:* = new T_UntypedToClassMore();
			d = sub;
			trace(d.gems);
		}
	}
}

class T_UntypedToClassData
{
	public var gems:int = 25;
}

class T_UntypedToClassMore extends T_UntypedToClassData
{
}
