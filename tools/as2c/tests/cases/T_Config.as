package
{
	// CONFIG::name compile constants (mxmlc -define; as2c --config, port.json "config"). The tests pass
	// none, so every one is undefined, which is false as in mxmlc: a CONFIG:: block is left out and a
	// CONFIG:: value reads false.
	public class T_Config
	{
		public static function run():void
		{
			CONFIG::debug {
				trace("the debug block ran");
			}
			var on:Boolean = CONFIG::debug;
			trace(on, CONFIG::release ? "release" : "no release");
			trace("after");
		}
	}
}
