package
{
	import flash.net.SharedObject;
	import flash.net.getClassByAlias;
	import flash.net.registerClassAlias;

	// A saved object of a class given a name with registerClassAlias comes back as that class, as in Flash
	// (AMF writes the alias). Level Up! registers "LevData" for its SavData and loads it into a SavData
	// variable: the library gave a plain Object back, the typed reads found other memory and the game's
	// "Load" did nothing after the console was switched off (2026-12-11). Without an alias it stays a plain Object.
	public class T_SaveAlias
	{
		public static function run():void
		{
			registerClassAlias("T_SaveAliasData", T_SaveAliasData);
			var d:T_SaveAliasData = new T_SaveAliasData();
			d.version = "1.0.3";
			d.gems = 25;
			d.levels = [2, 1];
			d.extra = "dynamic";
			var back:* = SharedObject.decode(SharedObject.encode({main: d, plain: {a: 1}}), [0]);
			trace(back.main is T_SaveAliasData, back.plain is T_SaveAliasData);
			if (back.main is T_SaveAliasData) {
				var typed:T_SaveAliasData = back.main;
				trace(typed.version, typed.gems, typed.levels.length, typed.extra);
			}
			// an alias the program did not register (another build): a plain Object with the same values
			var unknown:* = SharedObject.decode("cs7:Missingo1:s1:vd4;", [0]);
			trace(unknown is T_SaveAliasData, unknown.v);
			// Armor Games' AGI asks for each of its classes before it registers it (Demons vs Fairyland, 2026-12-23)
			trace(getClassByAlias("T_SaveAliasData") == T_SaveAliasData);
			try {
				getClassByAlias("Missing");
				trace("found");
			}
			catch (e:Error) {
				trace(e is ReferenceError, e.errorID, e.message);
			}
		}
	}
}

dynamic class T_SaveAliasData
{
	public var version:String;
	public var gems:int;
	public var levels:Array;
}
