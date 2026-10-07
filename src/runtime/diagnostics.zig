const c = @cImport({
    @cInclude("signal.h");
});

extern fn dave_diagnostic_begin(previous: *c.sigset_t) c_int;
extern fn dave_diagnostic_end(previous: *const c.sigset_t) void;

pub const Scope = struct {
    previous: c.sigset_t = undefined,
    active: bool = false,

    pub fn begin(self: *Scope) void {
        self.active = dave_diagnostic_begin(&self.previous) == 0;
    }

    pub fn end(self: *const Scope) void {
        if (self.active) dave_diagnostic_end(&self.previous);
    }
};
