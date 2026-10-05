const std = @import("std");
const sensors = @import("sensors");
const looper = @import("looper");
const equal = std.testing.expectEqual;
const expect = std.testing.expect;
fn noSensors() callconv(.c) c_int {
    return 0;
}
fn unexpectedEvent(_: c_int, _: c_int, raw: ?*anyopaque) callconv(.c) c_int {
    const count: *usize = @ptrCast(@alignCast(raw.?));
    count.* += 1;
    return 1;
}

test "verified absence has no default device or synthetic events and releases queue resources" {
    sensors.configure(noSensors);
    try expect(sensors.lookup("ASensorManager_getInstance") != null);
    try expect(sensors.lookup("configure") == null);
    const manager = sensors.ASensorManager_getInstance().?;
    try expect(sensors.ASensorManager_getInstance() == manager);
    try equal(0, sensors.ASensorManager_getSensorList(manager, null));
    try equal(-22, sensors.ASensorManager_getSensorList(null, null));
    try expect(sensors.ASensorManager_getDefaultSensor(manager, 1) == null);
    try expect(sensors.ASensorManager_getDefaultSensor(manager, 4) == null);
    const loop = looper.ALooper_prepare(1).?;
    const references = loop.references.load(.monotonic);
    const watches = loop.watches.items.len;
    try expect(sensors.ASensorManager_createEventQueue(manager, null, 1, null, null) == null);
    try expect(sensors.ASensorManager_createEventQueue(manager, loop, -1, null, null) == null);
    for (0..3) |_| {
        var callbacks: usize = 0;
        const queue = sensors.ASensorManager_createEventQueue(manager, loop, -2, unexpectedEvent, &callbacks).?;
        try equal(references + 1, loop.references.load(.monotonic));
        try equal(watches + 1, loop.watches.items.len);
        try equal(0, sensors.ASensorEventQueue_hasEvents(queue));
        var untouched: [128]u8 = @splat(0xab);
        try equal(-11, sensors.ASensorEventQueue_getEvents(queue, &untouched, 1));
        for (untouched) |byte| try equal(0xab, byte);
        try equal(0, sensors.ASensorEventQueue_getEvents(queue, null, 0));
        try equal(-22, sensors.ASensorEventQueue_enableSensor(queue, null));
        try equal(-22, sensors.ASensorEventQueue_disableSensor(queue, null));
        try equal(-22, sensors.ASensorEventQueue_setEventRate(queue, null, 1000));
        try equal(looper.timeout, looper.ALooper_pollOnce(1, null, null, null));
        try equal(0, callbacks);
        try equal(0, sensors.ASensorManager_destroyEventQueue(manager, queue));
        try equal(references, loop.references.load(.monotonic));
        try equal(watches, loop.watches.items.len);
    }
}
