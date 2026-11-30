# Advanced Usage

## When the Scheduler Isn't Running

Applications don't need `nvshare-scheduler` to run. If it isn't running when
an application starts, or it stops while applications run (it crashed, is
being upgraded or restarted), they carry on as if the scheduler were switched
off (`nvsharectl -S off`): they use the GPU without waiting for the lock, so
they may run at the same time. Each one logs a warning.

They try to reach the scheduler again every second. Once it's back, they
register with it and wait for the GPU lock as before.
