// Converted from Ruffle's test tests/swfs/avm2/function_object (https://github.com/ruffle-rs/ruffle,
// MIT OR Apache-2.0, Copyright (c) 2018 Ruffle LLC), as SWFRecomp-CC runs it. The expected
// output is Ruffle's output.txt.
package
{

	
	public class T_Rf_function_object
	{

		private var func:Function = new Function();
		
		public function T_Rf_function_object() {
			trace("Result: " + this.func(1, 2, 3, "Hi", null, new Object()));
			
			var newFunc = new Function();
			trace("Result: " + newFunc("a", [1, 2]));
		}
	
		public static function run():void
		{

			new T_Rf_function_object();
		}
	}


}

