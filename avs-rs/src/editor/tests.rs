use super::*;
#[test]
fn test_config_api_basic() {
    let avs = Avs::new(None, AvsAudioSource::External, AvsBeatSource::External, None)
        .unwrap();
    let root = avs.root().unwrap();
    assert!(root.config.get("test_param").is_none());
}

#[test]
fn test_config_parameter_list_access() {
    let avs = Avs::new(None, AvsAudioSource::External, AvsBeatSource::External, None)
        .unwrap();
    let root = avs.root().unwrap();
    let contributors = root.config.get("Contributors").unwrap();
    assert!(contributors.is_empty().unwrap());
    assert!(contributors.get(0).is_err());
}

#[test]
fn test_full_indexing_syntax() {
    let avs = Avs::new(None, AvsAudioSource::External, AvsBeatSource::External, None)
        .unwrap();
    let mut root = avs.root().unwrap();
    let contributors = root.config.get_mut("Contributors").unwrap();
    contributors
        .list_add(0, &[("Name", AvsConfigValue::String("Example".to_owned()))])
        .unwrap();
    let entry = contributors.get(0).unwrap();
    assert_eq!(entry.get("Name").unwrap().get_value::<String>().unwrap(), "Example");
}

#[test]
fn test_api_structure_compiles() {
    let avs = Avs::new(None, AvsAudioSource::External, AvsBeatSource::External, None)
        .unwrap();
    let root = avs.root().unwrap();
    assert!(!root.config.iter().collect::<Vec<_>>().is_empty());
}
