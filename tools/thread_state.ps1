$p = Get-Process -Id 68156 -ErrorAction SilentlyContinue
if ($p) {
  "PROC: {0} started {1:HH:mm:ss} CPU={2:N1}s threads={3} responding={4}" -f $p.ProcessName, $p.StartTime, $p.TotalProcessorTime.TotalSeconds, $p.Threads.Count, $p.Responding
  $p.Threads | Sort-Object Id | ForEach-Object {
    "T{0,-7} {1,-12} wait={2,-22} cpu={3:N3}s" -f $_.Id, $_.ThreadState, $_.WaitReason, $_.TotalProcessorTime.TotalSeconds
  }
} else { "OVERLAY GONE" }
$g = Get-Process -Id 63836 -ErrorAction SilentlyContinue
if ($g) { "GAME: responding={0}" -f $g.Responding }
