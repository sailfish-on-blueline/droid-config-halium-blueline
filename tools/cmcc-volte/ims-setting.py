#!/usr/bin/python3
"""Read and enable VLT_SETTING_ENABLED on the Pixel 3 Qualcomm IMS HAL."""

import ctypes as c
import signal
import struct
import sys


P = c.c_void_p
I = c.c_int
U = c.c_uint
Z = c.c_size_t
PREFIX = b"vendor.qti.hardware.radio.ims@1.0::"
VLT_SETTING_ENABLED = 11


class Parent(c.Structure):
    _fields_ = [("index", c.c_uint32), ("offset", c.c_uint32)]


def bind(library, name, result, *arguments):
    function = getattr(library, name)
    function.restype = result
    function.argtypes = arguments
    return function


def enable():
    gbinder = c.CDLL("libgbinder.so.1")
    glib = c.CDLL("libglib-2.0.so.0")
    callback = c.CFUNCTYPE(P, P, P, U, U, c.POINTER(I), P)
    timer = c.CFUNCTYPE(I, P)

    new_manager = bind(gbinder, "gbinder_servicemanager_new", P, c.c_char_p)
    lookup = bind(gbinder, "gbinder_servicemanager_get_service_sync", P, P, c.c_char_p, c.POINTER(I))
    new_client = bind(gbinder, "gbinder_client_new", P, P, c.c_char_p)
    new_object = bind(gbinder, "gbinder_servicemanager_new_local_object", P, P, c.c_char_p, callback, P)
    new_request = bind(gbinder, "gbinder_client_new_request", P, P)
    writer_init = bind(gbinder, "gbinder_local_request_init_writer", None, P, P)
    append_object = bind(gbinder, "gbinder_writer_append_local_object", None, P, P)
    append_int = bind(gbinder, "gbinder_writer_append_int32", None, P, U)
    append_buffer = bind(gbinder, "gbinder_writer_append_buffer_object", U, P, P, Z)
    append_child = bind(gbinder, "gbinder_writer_append_buffer_object_with_parent", U, P, P, Z,
                        c.POINTER(Parent))
    request_reply = bind(gbinder, "gbinder_client_transact_sync_reply", P, P, U, P, c.POINTER(I))
    request_oneway = bind(gbinder, "gbinder_client_transact_sync_oneway", I, P, U, P)
    unref_request = bind(gbinder, "gbinder_local_request_unref", None, P)
    unref_reply = bind(gbinder, "gbinder_remote_reply_unref", None, P)
    reader_init = bind(gbinder, "gbinder_remote_request_init_reader", None, P, P)
    read_int = bind(gbinder, "gbinder_reader_read_int32", I, P, c.POINTER(I))
    read_struct = bind(gbinder, "gbinder_reader_read_hidl_struct1", P, P, Z)
    loop_new = bind(glib, "g_main_loop_new", P, P, I)
    loop_run = bind(glib, "g_main_loop_run", None, P)
    loop_quit = bind(glib, "g_main_loop_quit", None, P)
    add_timeout = bind(glib, "g_timeout_add", U, U, timer, P)
    remove_source = bind(glib, "g_source_remove", I, U)

    loop = loop_new(None, 0)
    expected_code = 0
    token = 8100
    responses = []

    @callback
    def response(_object, request, code, _flags, status, _data):
        status[0] = 0
        request_token, error = I(), I()
        reader = (P * 6)()
        reader_init(request, reader)
        if code != expected_code or not read_int(reader, c.byref(request_token)) or request_token.value != token:
            return None
        if not read_int(reader, c.byref(error)):
            responses.append(RuntimeError("Missing IMS response error field"))
        elif error.value:
            responses.append(RuntimeError(f"Qualcomm IMS response error {error.value}"))
        elif code == 10:  # getConfigResponse
            address = read_struct(reader, 40)
            if address:
                item, has_boolean, boolean, integer = struct.unpack_from(
                    "<i??2xi", c.string_at(address, 40)
                )
                value = int(boolean) if has_boolean else integer
                if item == VLT_SETTING_ENABLED and value in (0, 1):
                    responses.append(value)
            if not responses:
                responses.append(RuntimeError("Unexpected LTE voice configuration data"))
        else:
            responses.append(None)
        loop_quit(loop)
        return None

    @callback
    def indication(_object, _request, _code, _flags, status, _data):
        status[0] = 0
        return None

    @timer
    def expire(_data):
        loop_quit(loop)
        return 0

    manager = new_manager(b"/dev/hwbinder")
    status = I()
    remote = lookup(manager, PREFIX + b"IImsRadio/imsradio0", c.byref(status))
    if not remote or status.value:
        raise RuntimeError("Could not open Qualcomm IMS radio 0")
    client = new_client(remote, PREFIX + b"IImsRadio")
    reply_object = new_object(manager, PREFIX + b"IImsRadioResponse", response, None)
    indication_object = new_object(manager, PREFIX + b"IImsRadioIndication", indication, None)
    request = new_request(client)
    if not all((client, reply_object, indication_object, request)):
        raise RuntimeError("Could not allocate IMS callbacks")
    try:
        writer = (P * 4)()
        writer_init(request, writer)
        append_object(writer, reply_object)
        append_object(writer, indication_object)
        reply = request_reply(client, 1, request, c.byref(status))  # setCallback
        if reply:
            unref_reply(reply)
        if status.value:
            raise RuntimeError(f"Could not register IMS callbacks ({status.value})")
    finally:
        unref_request(request)

    def config(set_value=False):
        nonlocal token, expected_code
        token += 1
        expected_code = 9 if set_value else 10
        responses.clear()
        request = new_request(client)
        if not request:
            raise RuntimeError("Could not allocate the IMS request")
        try:
            writer = (P * 4)()
            writer_init(request, writer)
            append_int(writer, token)
            # Qualcomm IImsRadio 1.0 ConfigInfo with an empty HIDL string.
            raw, empty = c.create_string_buffer(40), c.create_string_buffer(1)
            struct.pack_into("<i??2xi", raw, 0, VLT_SETTING_ENABLED, True,
                             set_value, 1 if set_value else 2147483647)
            struct.pack_into("<Q", raw, 16, c.addressof(empty))
            struct.pack_into("<i", raw, 32, 0 if set_value else 6)
            index = append_buffer(writer, raw, len(raw))
            append_child(writer, empty, len(empty), c.byref(Parent(index, 16)))
            error = request_oneway(client, 12 if set_value else 13, request)
            if error:
                raise RuntimeError(f"IMS configuration transport error {error}")
        finally:
            unref_request(request)
        if not responses:
            source = add_timeout(4500, expire, None)
            loop_run(loop)
            if not responses:
                raise RuntimeError("No IMS configuration response")
            remove_source(source)
        if isinstance(responses[0], RuntimeError):
            raise responses[0]
        return responses[0]

    if config() == 0:
        config(set_value=True)
        if config() != 1:
            raise RuntimeError("LTE voice setting did not read back as enabled")
    print("VLT_SETTING_ENABLED=1")


if __name__ == "__main__":
    signal.alarm(22)
    try:
        enable()
    except (OSError, RuntimeError) as error:
        sys.exit(str(error))
