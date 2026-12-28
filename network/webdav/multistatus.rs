// Copyright 2026 The Chromium Authors
// Pull one response at a time. The network helper stops reading at a Mojo
// page boundary and resumes the same XML parser on NextPage.
use std::io::{self, BufReader, Read};
use xml::reader::{ParserConfig, XmlEvent};

#[cxx::bridge(namespace = "crfiles::dav")]
mod ffi {
    #[derive(Default)]
    struct DavRow {
        href: String,
        directory: bool,
        size: String,
        modified: String,
        created: String,
        etag: String,
        ok: bool,
        end: bool,
    }
    unsafe extern "C++" {
        include!("crFiles/network/webdav/xml_input.h");
        type XmlInput;
        #[cxx_name = "Read"]
        fn read_bytes(self: &XmlInput, data: &mut [u8]) -> i32;
    }
    extern "Rust" {
        type MultiStatus;
        fn open_xml(source: UniquePtr<XmlInput>) -> Box<MultiStatus>;
        fn read_row(self: &mut MultiStatus) -> DavRow;
    }
}

struct Body(cxx::UniquePtr<ffi::XmlInput>);
impl Read for Body {
    fn read(&mut self, dst: &mut [u8]) -> io::Result<usize> {
        let n = self.0.read_bytes(dst);
        if n < 0 || n as usize > dst.len() {
            return Err(io::Error::other("WebDAV response read failed"));
        }
        Ok(n as usize)
    }
}

struct MultiStatus {
    reader: xml::reader::EventReader<BufReader<Body>>,
    stack: Vec<String>,
    root: bool,
}

fn open_xml(source: cxx::UniquePtr<ffi::XmlInput>) -> Box<MultiStatus> {
    let config = ParserConfig::new()
        .allow_multiple_root_elements(false)
        .max_name_length(1024)
        .max_attributes(128)
        .max_attribute_length(8192)
        .max_data_length(65536)
        .max_entity_expansion_length(64)
        .max_entity_expansion_depth(1);
    Box::new(MultiStatus {
        reader: config.create_reader(BufReader::with_capacity(65536, Body(source))),
        stack: Vec::new(),
        root: false,
    })
}

fn success(status: &str) -> bool {
    status.split_ascii_whitespace().nth(1).is_some_and(|v| v.len() == 3 && v.starts_with('2') && v.bytes().all(|b| b.is_ascii_digit()))
}

impl MultiStatus {
    fn read_row(&mut self) -> ffi::DavRow {
        self.next_response().unwrap_or_default()
    }

    fn next_response(&mut self) -> Option<ffi::DavRow> {
        let mut row = ffi::DavRow::default();
        let mut properties = ffi::DavRow::default();
        let mut text = String::new();
        loop {
            match self.reader.next().ok()? {
                XmlEvent::Doctype { .. } => return None,
                XmlEvent::StartElement { name, .. } => {
                    if self.stack.len() >= 48 { return None; }
                    let tag = if name.namespace.as_deref() == Some("DAV:") {
                        name.local_name
                    } else { String::new() };
                    if self.stack.is_empty() {
                        if self.root || tag != "multistatus" { return None; }
                        self.root = true;
                    }
                    self.stack.push(tag);
                    text.clear();
                }
                XmlEvent::Characters(s) | XmlEvent::CData(s) | XmlEvent::Whitespace(s) => {
                    if text.len() + s.len() > 16384 { return None; }
                    text.push_str(&s);
                }
                XmlEvent::EndElement { .. } => {
                    let tag = self.stack.pop()?;
                    let stack = &self.stack;
                    if stack.len() == 1 && tag == "response" {
                        if row.href.is_empty() || !row.ok { return None; }
                        return Some(row);
                    }
                    if stack.len() >= 2 && stack[1] == "response" {
                        if stack.len() == 2 {
                            match tag.as_str() {
                                "href" if row.href.is_empty() => row.href = text.trim().to_owned(),
                                "href" => return None,
                                "status" if !success(&text) => return None,
                                "propstat" => {
                                    if properties.ok {
                                        row.ok = true;
                                        row.directory |= properties.directory;
                                        if !properties.size.is_empty() { row.size = properties.size; }
                                        if !properties.modified.is_empty() { row.modified = properties.modified; }
                                        if !properties.created.is_empty() { row.created = properties.created; }
                                        if !properties.etag.is_empty() { row.etag = properties.etag; }
                                    }
                                    properties = ffi::DavRow::default();
                                }
                                _ => {}
                            }
                        } else if stack[2] == "propstat" {
                            if stack.len() == 3 && tag == "status" {
                                properties.ok = success(&text);
                            } else if stack.len() >= 4 && stack[3] == "prop" {
                                if stack.len() == 5 && stack[4] == "resourcetype" && tag == "collection" {
                                    properties.directory = true;
                                } else if stack.len() == 4 {
                                    match tag.as_str() {
                                        "getcontentlength" => properties.size = text.trim().to_owned(),
                                        "getlastmodified" => properties.modified = text.trim().to_owned(),
                                        "creationdate" => properties.created = text.trim().to_owned(),
                                        "getetag" => properties.etag = text.trim().to_owned(),
                                        _ => {}
                                    }
                                }
                            }
                        }
                    }
                    text.clear();
                }
                XmlEvent::EndDocument if self.root && self.stack.is_empty() => {
                    return Some(ffi::DavRow { ok: true, end: true, ..Default::default() });
                }
                XmlEvent::EndDocument => return None,
                _ => {}
            }
        }
    }
}
