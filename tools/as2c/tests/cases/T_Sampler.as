// flash.sampler and flash.debugger (2026-12-23): a program with a profiler built in, or an enterDebugger() left in it, did not
// translate. Outside the debug player these functions do nothing.
package {
	import flash.debugger.enterDebugger;
	import flash.sampler.Sample;
	import flash.sampler.StackFrame;
	import flash.sampler.getSampleCount;
	import flash.sampler.getSamples;
	import flash.sampler.getSize;
	import flash.sampler.startSampling;
	import flash.sampler.stopSampling;

	public class T_Sampler {
		public static function run():void {
			enterDebugger();
			startSampling();
			var list:Array = [1, 2, 3];
			stopSampling();
			trace(getSampleCount(), getSize(list), getSamples());
			var n:int = 0;
			for each (var s:Sample in getSamples())
				n++;
			var f:StackFrame = new StackFrame();
			f.name = "a.B/c";
			trace(n, f);
		}
	}
}
