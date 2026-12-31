use super::*;
use std::hash::{Hash, Hasher};
use std::mem::MaybeUninit;

#[cfg(test)]
mod tests;

#[derive(Clone, Debug, Default, FromCEnum, PartialEq)]
#[repr(i32)]
pub enum AvsParameterType {
    #[default]
    Invalid = AVS_PARAM_INVALID,
    Action = AVS_PARAM_ACTION,
    Bool = AVS_PARAM_BOOL,
    Int = AVS_PARAM_INT,
    Float = AVS_PARAM_FLOAT,
    Color = AVS_PARAM_COLOR,
    String = AVS_PARAM_STRING,
    Select = AVS_PARAM_SELECT,
    Resource = AVS_PARAM_RESOURCE,
    List = AVS_PARAM_LIST,
    IntArray = AVS_PARAM_INT_ARRAY,
    FloatArray = AVS_PARAM_FLOAT_ARRAY,
    ColorArray = AVS_PARAM_COLOR_ARRAY,
}

#[derive(Debug)]
pub struct AvsEffect {
    pub handle: AVS_Effect_Handle,
    pub group: String,
    pub name: String,
    pub help: String,
    pub parameters: Vec<AvsParameter>,
    pub can_have_child_components: bool,
    pub is_user_creatable: bool,
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct AvsParameter {
    pub handle: AVS_Parameter_Handle,
    pub r#type: AvsParameterType,
    pub name: String,
    pub description: Option<String>,
    pub is_global: bool,
    pub int_min: i64,
    pub int_max: i64,
    pub float_min: f64,
    pub float_max: f64,
    pub options: Option<Vec<String>>,
    pub children: Vec<AvsParameter>,
    pub children_min: u32,
    pub children_max: u32,
}

#[avs_binding_macros::serialize_ffi]
impl Avs {
    pub fn effect_from_handle(&self, handle: AVS_Effect_Handle) -> Option<&AvsEffect> {
        self.effect_library.get(&handle)
    }

    pub fn effect_from_name(&self, name: &str) -> Option<&AvsEffect> {
        self.effects().find(|effect| effect.name == name)
    }

    pub fn effects(&self) -> impl Iterator<Item = &AvsEffect> {
        self.effect_library.values()
    }

    pub fn refresh_effect_library(&mut self) -> Result<(), AvsError> {
        self.effect_library = Self::load_effect_library(self.instance.handle)?;
        Ok(())
    }

    pub(super) fn load_effect_library(
        avs: AVS_Handle,
    ) -> Result<BTreeMap<AVS_Effect_Handle, AvsEffect>, AvsError> {
        let mut length = 0;
        let ptr = unsafe { avs_effect_library(avs, &mut length) };
        if ptr.is_null() {
            return Err(AvsError::last(avs, "effect_library"));
        }
        let handles = unsafe { borrowed_slice(ptr, length) }?.to_vec();
        handles
            .into_iter()
            .map(|handle| Ok((handle, Self::load_effect_info(avs, handle)?)))
            .collect()
    }

    fn load_effect_info(
        avs: AVS_Handle,
        effect: AVS_Effect_Handle,
    ) -> Result<AvsEffect, AvsError> {
        let mut info = MaybeUninit::uninit();
        if !unsafe { avs_effect_info(avs, effect, info.as_mut_ptr()) } {
            return Err(AvsError::last(avs, "effect_info"));
        }
        let info = unsafe { info.assume_init() };
        Ok(AvsEffect {
            handle: effect,
            group: str_from_c_lossy_or_empty(info.group),
            name: str_from_c_lossy_or_empty(info.name),
            help: str_from_c_lossy_or_empty(info.help),
            parameters: Self::load_parameters(
                avs,
                effect,
                info.parameters,
                info.parameters_length as usize,
            )?,
            can_have_child_components: info.can_have_child_components,
            is_user_creatable: info.is_user_creatable,
        })
    }

    fn load_parameters(
        avs: AVS_Handle,
        effect: AVS_Effect_Handle,
        ptr: *const AVS_Parameter_Handle,
        length: usize,
    ) -> Result<Vec<AvsParameter>, AvsError> {
        let handles = unsafe { borrowed_slice(ptr, length) }?.to_vec();
        handles
            .into_iter()
            .map(|handle| Self::load_parameter_info(avs, effect, handle))
            .collect()
    }

    pub fn parameter_info(
        &self,
        effect: AVS_Effect_Handle,
        parameter: AVS_Parameter_Handle,
    ) -> Result<AvsParameter, AvsError> {
        Self::load_parameter_info(self.instance.handle, effect, parameter)
    }

    fn load_parameter_info(
        avs: AVS_Handle,
        effect: AVS_Effect_Handle,
        parameter: AVS_Parameter_Handle,
    ) -> Result<AvsParameter, AvsError> {
        let mut info = MaybeUninit::uninit();
        if !unsafe { avs_parameter_info(avs, effect, parameter, info.as_mut_ptr()) } {
            return Err(AvsError::last(avs, "parameter_info"));
        }
        let info = unsafe { info.assume_init() };
        let options_length = usize::try_from(info.options_length)
            .map_err(|_| AvsError::with_str("parameter_info: invalid option count"))?;
        let options = if info.options.is_null() && options_length == 0 {
            None
        } else {
            Some(
                unsafe { borrowed_slice(info.options, options_length) }?
                    .iter()
                    .map(|&ptr| str_from_c_lossy_or_empty(ptr))
                    .collect(),
            )
        };
        Ok(AvsParameter {
            handle: parameter,
            r#type: AvsParameterType::from_value(info.type_).ok_or_else(|| {
                AvsError::with_str("parameter_info: unsupported parameter type")
            })?,
            name: str_from_c_lossy(info.name)
                .ok_or_else(|| AvsError::with_str("parameter_info: null name"))?,
            description: str_from_c_lossy(info.description),
            is_global: info.is_global,
            int_min: info.int_min,
            int_max: info.int_max,
            float_min: info.float_min,
            float_max: info.float_max,
            options,
            children: Self::load_parameters(
                avs,
                effect,
                info.children,
                info.children_length as usize,
            )?,
            children_min: info.children_length_min,
            children_max: info.children_length_max,
        })
    }
}

#[derive(Debug, Default, FromCEnum, PartialEq)]
#[repr(i32)]
pub enum AvsComponentPosition {
    DontCare = AVS_COMPONENT_POSITION_DONTCARE,
    Before = AVS_COMPONENT_POSITION_BEFORE,
    #[default]
    After = AVS_COMPONENT_POSITION_AFTER,
    Child = AVS_COMPONENT_POSITION_CHILD,
}

#[derive(Debug)]
pub struct AvsComponent {
    instance: Rc<AvsInstance>,
    handle: AVS_Component_Handle,
    effect: AVS_Effect_Handle,
    pub enabled: bool,
    pub comment: String,
    pub config: AvsComponentConfig,
}

impl AvsComponent {
    pub fn handle(&self) -> AVS_Component_Handle {
        self.handle
    }
    pub fn effect_handle(&self) -> AVS_Effect_Handle {
        self.effect
    }
}
impl PartialEq for AvsComponent {
    fn eq(&self, other: &Self) -> bool {
        self.handle == other.handle
    }
}
impl Eq for AvsComponent {}
impl Hash for AvsComponent {
    fn hash<H: Hasher>(&self, state: &mut H) {
        self.handle.hash(state);
    }
}

#[derive(Debug, PartialEq)]
pub struct AvsComponentCreated {
    pub component: AvsComponent,
    pub parent: AvsComponent,
    pub position: u32,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct AvsComponentLocation {
    pub parent: AVS_Component_Handle,
    pub position: u32,
}
impl From<AVS_Component_Change_Location> for AvsComponentLocation {
    fn from(value: AVS_Component_Change_Location) -> Self {
        Self { parent: value.parent, position: value.position }
    }
}
#[derive(Debug, PartialEq, Eq)]
pub struct AvsComponentDeleted {
    pub component: AVS_Component_Handle,
    pub location: AvsComponentLocation,
}
#[derive(Debug, PartialEq, Eq)]
pub struct AvsComponentMoved {
    pub component: AVS_Component_Handle,
    pub from: AvsComponentLocation,
    pub to: AvsComponentLocation,
}

#[avs_binding_macros::serialize_ffi]
impl Avs {
    fn owns(&self, component: &AvsComponent) -> Result<(), AvsError> {
        if Rc::ptr_eq(&self.instance, &component.instance) {
            Ok(())
        } else {
            Err(AvsError::with_str("component belongs to another AVS instance"))
        }
    }

    pub fn root(&self) -> Result<AvsComponent, AvsError> {
        let handle = unsafe { avs_component_root(self.instance.handle) };
        if handle == 0 {
            return Err(self.error("component_root"));
        }
        self.component_from_handle(handle)
    }

    pub fn component_from_handle(
        &self,
        handle: AVS_Component_Handle,
    ) -> Result<AvsComponent, AvsError> {
        let effect_handle =
            unsafe { avs_component_effect(self.instance.handle, handle) };
        if effect_handle == 0 {
            return Err(self.error("component_effect"));
        }
        let effect = self
            .effect_from_handle(effect_handle)
            .ok_or_else(|| self.error("component_effect"))?;
        let mut properties = MaybeUninit::uninit();
        self.check(
            unsafe {
                avs_component_properties_get(
                    self.instance.handle,
                    handle,
                    properties.as_mut_ptr(),
                )
            },
            "component_properties_get",
        )?;
        let properties = unsafe { properties.assume_init() };
        Ok(AvsComponent {
            instance: self.instance.clone(),
            handle,
            effect: effect_handle,
            enabled: properties.enabled,
            comment: str_from_c_lossy_or_empty(properties.comment),
            config: AvsComponentConfig::new(
                self.instance.clone(),
                handle,
                effect_handle,
                &effect.parameters,
                Vec::new(),
            ),
        })
    }

    pub fn component_refresh(
        &self,
        component: &AvsComponent,
    ) -> Result<AvsComponent, AvsError> {
        self.owns(component)?;
        self.component_from_handle(component.handle)
    }

    pub fn component_children(
        &self,
        component: &AvsComponent,
    ) -> Result<Vec<AvsComponent>, AvsError> {
        self.owns(component)?;
        let mut length = 0;
        let ptr = unsafe {
            avs_component_children(self.instance.handle, component.handle, &mut length)
        };
        AvsError::check_last(self.instance.handle, "component_children")?;
        let handles = unsafe { borrowed_slice(ptr, length) }?.to_vec();
        handles.into_iter().map(|handle| self.component_from_handle(handle)).collect()
    }

    pub fn component_can_have_child_components(
        &self,
        component: &AvsComponent,
    ) -> Result<bool, AvsError> {
        self.owns(component)?;
        let result = unsafe {
            avs_component_can_have_child_components(
                self.instance.handle,
                component.handle,
            )
        };
        AvsError::check_last(
            self.instance.handle,
            "component_can_have_child_components",
        )?;
        Ok(result)
    }

    pub fn component_effect(
        &self,
        component: &AvsComponent,
    ) -> Result<&AvsEffect, AvsError> {
        self.owns(component)?;
        let effect =
            unsafe { avs_component_effect(self.instance.handle, component.handle) };
        if effect == 0 {
            return Err(self.error("component_effect"));
        }
        self.effect_from_handle(effect).ok_or_else(|| self.error("component_effect"))
    }

    pub fn component_name(&self, component: &AvsComponent) -> Result<String, AvsError> {
        self.component_effect(component).map(|effect| effect.name.clone())
    }

    pub fn component_properties_set(
        &self,
        component: &mut AvsComponent,
        enabled: bool,
        comment: &str,
    ) -> Result<(), AvsError> {
        self.owns(component)?;
        let text = CString::new(comment).map_err(|_| {
            AvsError::with_str("component_properties_set: null byte in comment")
        })?;
        self.check(
            unsafe {
                avs_component_properties_set(
                    self.instance.handle,
                    component.handle,
                    AVS_Component_Properties { enabled, comment: text.as_ptr() },
                )
            },
            "component_properties_set",
        )?;
        component.enabled = enabled;
        component.comment = comment.to_owned();
        Ok(())
    }

    fn created(
        &self,
        change: AVS_Component_Change,
        operation: &str,
    ) -> Result<AvsComponentCreated, AvsError> {
        self.check(change.success, operation)?;
        Ok(AvsComponentCreated {
            component: self.component_from_handle(change.component)?,
            parent: self.component_from_handle(change.location.parent)?,
            position: change.location.position,
        })
    }

    pub fn component_create(
        &mut self,
        effect: AVS_Effect_Handle,
        relative_to: &AvsComponent,
        direction: AvsComponentPosition,
    ) -> Result<AvsComponentCreated, AvsError> {
        self.owns(relative_to)?;
        self.created(
            unsafe {
                avs_component_create(
                    self.instance.handle,
                    effect,
                    relative_to.handle,
                    direction.to_value(),
                )
            },
            "component_create",
        )
    }

    pub fn create(
        &mut self,
        name: &str,
        relative_to: &AvsComponent,
        direction: AvsComponentPosition,
    ) -> Result<AvsComponentCreated, AvsError> {
        let effect = self
            .effect_from_name(name)
            .ok_or_else(|| {
                AvsError::with_string(format!("create: unknown effect {name:?}"))
            })?
            .handle;
        self.component_create(effect, relative_to, direction)
    }

    pub fn component_duplicate(
        &mut self,
        component: &AvsComponent,
    ) -> Result<AvsComponentCreated, AvsError> {
        self.owns(component)?;
        self.created(
            unsafe { avs_component_duplicate(self.instance.handle, component.handle) },
            "component_duplicate",
        )
    }

    pub fn component_move(
        &mut self,
        component: &AvsComponent,
        relative_to: &AvsComponent,
        direction: AvsComponentPosition,
    ) -> Result<AvsComponentMoved, AvsError> {
        self.owns(component)?;
        self.owns(relative_to)?;
        let change = unsafe {
            avs_component_move(
                self.instance.handle,
                component.handle,
                relative_to.handle,
                direction.to_value(),
            )
        };
        self.check(change.success, "component_move")?;
        Ok(AvsComponentMoved {
            component: change.component,
            from: change.from.into(),
            to: change.to.into(),
        })
    }

    pub fn component_delete(
        &mut self,
        component: &AvsComponent,
    ) -> Result<AvsComponentDeleted, AvsError> {
        self.owns(component)?;
        let change =
            unsafe { avs_component_delete(self.instance.handle, component.handle) };
        self.check(change.success, "component_delete")?;
        Ok(AvsComponentDeleted {
            component: change.component,
            location: change.location.into(),
        })
    }
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub struct AvsColor {
    pub r: f32,
    pub g: f32,
    pub b: f32,
    pub a: f32,
}
impl From<u64> for AvsColor {
    fn from(value: u64) -> Self {
        Self {
            r: ((value >> 16) & 255) as f32 / 255.0,
            g: ((value >> 8) & 255) as f32 / 255.0,
            b: (value & 255) as f32 / 255.0,
            a: ((value >> 24) & 255) as f32 / 255.0,
        }
    }
}
impl TryFrom<&AvsColor> for u64 {
    type Error = AvsError;
    fn try_from(color: &AvsColor) -> Result<Self, Self::Error> {
        let mut packed = 0;
        for (channel, shift) in
            [(color.r, 16), (color.g, 8), (color.b, 0), (color.a, 24)]
        {
            if !channel.is_finite() || !(0.0..=1.0).contains(&channel) {
                return Err(AvsError::with_str(
                    "Color channels must be finite and between 0 and 1",
                ));
            }
            packed |= ((channel * 255.0).round() as u64) << shift;
        }
        Ok(packed)
    }
}

#[derive(Debug, Default, PartialEq)]
pub enum AvsConfigValue {
    #[default]
    Invalid,
    List,
    Action,
    Bool(bool),
    Int(i64),
    Float(f64),
    Color(AvsColor),
    String(String),
    Select(i64),
    Resource(String),
    IntArray(Vec<i64>),
    FloatArray(Vec<f64>),
    ColorArray(Vec<AvsColor>),
}

struct PreparedValue {
    value: AVS_Value,
    _text: Option<CString>,
}
impl AvsConfigValue {
    fn prepare(&self, kind: &AvsParameterType) -> Result<PreparedValue, AvsError> {
        let mut text = None;
        let value = match (self, kind) {
            (Self::Bool(v), AvsParameterType::Bool) => AVS_Value { b: *v },
            (Self::Int(v), AvsParameterType::Int)
            | (Self::Select(v), AvsParameterType::Select) => AVS_Value { i: *v },
            (Self::Float(v), AvsParameterType::Float) => AVS_Value { f: *v },
            (Self::Color(v), AvsParameterType::Color) => {
                AVS_Value { c: u64::try_from(v)? }
            }
            (Self::String(v), AvsParameterType::String)
            | (Self::Resource(v), AvsParameterType::Resource) => {
                let string = CString::new(v.as_str())
                    .map_err(|_| AvsError::with_str("null byte in parameter value"))?;
                let value = AVS_Value { s: string.as_ptr() };
                text = Some(string);
                value
            }
            _ => {
                return Err(AvsError::with_string(format!(
                    "parameter type mismatch or read-only type: {kind:?}"
                )))
            }
        };
        Ok(PreparedValue { value, _text: text })
    }
}

#[derive(Debug)]
pub struct AvsComponentConfig {
    parameters: Vec<AvsConfigParameter>,
}
impl AvsComponentConfig {
    fn new(
        avs: Rc<AvsInstance>,
        component: AVS_Component_Handle,
        effect: AVS_Effect_Handle,
        parameters: &[AvsParameter],
        ancestors: Vec<(AVS_Parameter_Handle, i64)>,
    ) -> Self {
        Self {
            parameters: parameters
                .iter()
                .map(|parameter| AvsConfigParameter {
                    avs: avs.clone(),
                    component,
                    effect,
                    parameter: Rc::new(parameter.clone()),
                    ancestors: ancestors.clone(),
                })
                .collect(),
        }
    }
    pub fn get(&self, key: &str) -> Option<&AvsConfigParameter> {
        self.parameters.iter().find(|parameter| parameter.parameter.name == key)
    }
    pub fn get_mut(&mut self, key: &str) -> Option<&mut AvsConfigParameter> {
        self.parameters.iter_mut().find(|parameter| parameter.parameter.name == key)
    }
    pub fn iter(&self) -> impl Iterator<Item = (&str, &AvsConfigParameter)> {
        self.parameters
            .iter()
            .map(|parameter| (parameter.parameter.name.as_str(), parameter))
    }
}

#[derive(Debug)]
pub struct AvsConfigParameter {
    avs: Rc<AvsInstance>,
    component: AVS_Component_Handle,
    effect: AVS_Effect_Handle,
    parameter: Rc<AvsParameter>,
    ancestors: Vec<(AVS_Parameter_Handle, i64)>,
}
impl PartialEq for AvsConfigParameter {
    fn eq(&self, other: &Self) -> bool {
        Rc::ptr_eq(&self.avs, &other.avs)
            && self.component == other.component
            && self.parameter.handle == other.parameter.handle
            && self.ancestors == other.ancestors
    }
}

macro_rules! parameter_call {
    ($this:ident, $function:ident $(, $arg:expr)* $(,)?) => {
        $this.invoke(stringify!($function), |depth, path| unsafe {
            $function($this.avs.handle, $this.component, $this.parameter.handle, $($arg,)* depth, path)
        })
    };
}

#[avs_binding_macros::serialize_ffi]
impl AvsConfigParameter {
    pub fn info(&self) -> Result<AvsParameter, AvsError> {
        self.validate()?;
        Avs::load_parameter_info(self.avs.handle, self.effect, self.parameter.handle)
    }

    fn validate(&self) -> Result<Vec<i64>, AvsError> {
        let effect = unsafe { avs_component_effect(self.avs.handle, self.component) };
        if effect == 0 {
            return Err(AvsError::last(self.avs.handle, "parameter component"));
        }
        if effect != self.effect {
            return Err(AvsError::with_str("component effect changed"));
        }
        let mut path = Vec::new();
        for &(parameter, index) in &self.ancestors {
            let depth = u32::try_from(path.len())
                .map_err(|_| AvsError::with_str("list path too deep"))?;
            let length = unsafe {
                avs_parameter_list_length(
                    self.avs.handle,
                    self.component,
                    parameter,
                    depth,
                    path.as_ptr(),
                )
            };
            AvsError::check_last(self.avs.handle, "parameter list path")?;
            if index < 0 || index >= length {
                return Err(AvsError::with_str("list path index out of bounds"));
            }
            path.push(index);
        }
        Ok(path)
    }

    fn invoke<T>(
        &self,
        operation: &str,
        call: impl FnOnce(u32, *const i64) -> T,
    ) -> Result<T, AvsError> {
        let path = self.validate()?;
        let depth = u32::try_from(path.len())
            .map_err(|_| AvsError::with_str("list path too deep"))?;
        let result = call(depth, path.as_ptr());
        AvsError::check_last(self.avs.handle, operation)?;
        Ok(result)
    }

    fn check(&self, success: bool, operation: &str) -> Result<(), AvsError> {
        if success {
            Ok(())
        } else {
            Err(AvsError::last(self.avs.handle, operation))
        }
    }

    fn require_list(&self) -> Result<(), AvsError> {
        if self.parameter.r#type == AvsParameterType::List {
            Ok(())
        } else {
            Err(AvsError::with_str("parameter is not a list"))
        }
    }

    pub fn len(&self) -> Result<usize, AvsError> {
        self.require_list()?;
        usize::try_from(parameter_call!(self, avs_parameter_list_length)?)
            .map_err(|_| AvsError::last(self.avs.handle, "parameter_list_length"))
    }
    pub fn is_empty(&self) -> Result<bool, AvsError> {
        Ok(self.len()? == 0)
    }

    pub fn get(&self, index: usize) -> Result<AvsComponentConfig, AvsError> {
        if index >= self.len()? {
            return Err(AvsError::with_string(format!(
                "List index {index} out of bounds"
            )));
        }
        let index = i64::try_from(index)
            .map_err(|_| AvsError::with_str("list index overflow"))?;
        let mut ancestors = self.ancestors.clone();
        ancestors.push((self.parameter.handle, index));
        Ok(AvsComponentConfig::new(
            self.avs.clone(),
            self.component,
            self.effect,
            &self.parameter.children,
            ancestors,
        ))
    }
    pub fn get_mut(&mut self, index: usize) -> Result<AvsComponentConfig, AvsError> {
        self.get(index)
    }

    pub fn list_add(
        &mut self,
        before: i64,
        values: &[(&str, AvsConfigValue)],
    ) -> Result<(), AvsError> {
        self.require_list()?;
        let prepared = values
            .iter()
            .map(|(name, value)| {
                let parameter = self
                    .parameter
                    .children
                    .iter()
                    .find(|parameter| parameter.name == *name)
                    .ok_or_else(|| {
                        AvsError::with_string(format!("unknown list child {name:?}"))
                    })?;
                Ok((parameter.handle, value.prepare(&parameter.r#type)?))
            })
            .collect::<Result<Vec<_>, AvsError>>()?;
        let values = prepared
            .iter()
            .map(|(parameter, value)| AVS_Parameter_Value {
                parameter: *parameter,
                value: value.value,
            })
            .collect::<Vec<_>>();
        let count = u32::try_from(values.len())
            .map_err(|_| AvsError::with_str("too many initial values"))?;
        self.check(
            parameter_call!(
                self,
                avs_parameter_list_element_add,
                before,
                count,
                values.as_ptr()
            )?,
            "list_add",
        )
    }
    pub fn list_move(&mut self, from: i64, to: i64) -> Result<(), AvsError> {
        self.require_list()?;
        self.check(
            parameter_call!(self, avs_parameter_list_element_move, from, to)?,
            "list_move",
        )
    }
    pub fn list_remove(&mut self, index: i64) -> Result<(), AvsError> {
        self.require_list()?;
        self.check(
            parameter_call!(self, avs_parameter_list_element_remove, index)?,
            "list_remove",
        )
    }
    pub fn run_action(&self) -> Result<(), AvsError> {
        if self.parameter.r#type != AvsParameterType::Action {
            return Err(AvsError::with_str("parameter is not an action"));
        }
        self.check(parameter_call!(self, avs_parameter_run_action)?, "run_action")
    }

    pub fn get_value<T>(&self) -> Result<T, AvsError>
    where
        T: TryFrom<AvsConfigValue, Error = AvsError>,
    {
        self.get_config_value()?.try_into()
    }

    pub fn get_config_value(&self) -> Result<AvsConfigValue, AvsError> {
        use AvsConfigValue as V;
        use AvsParameterType as T;
        Ok(match self.parameter.r#type {
            T::Invalid | T::Action => {
                return Err(AvsError::with_str("parameter has no readable value"))
            }
            T::List => {
                self.validate()?;
                V::List
            }
            T::Bool => V::Bool(parameter_call!(self, avs_parameter_get_bool)?),
            T::Int => V::Int(parameter_call!(self, avs_parameter_get_int)?),
            T::Select => V::Select(parameter_call!(self, avs_parameter_get_int)?),
            T::Float => V::Float(parameter_call!(self, avs_parameter_get_float)?),
            T::Color => {
                V::Color(parameter_call!(self, avs_parameter_get_color)?.into())
            }
            T::String | T::Resource => {
                let ptr = parameter_call!(self, avs_parameter_get_string)?;
                let text = str_from_c_lossy(ptr)
                    .ok_or_else(|| AvsError::with_str("null parameter string"))?;
                if self.parameter.r#type == T::String {
                    V::String(text)
                } else {
                    V::Resource(text)
                }
            }
            T::IntArray => {
                let mut length = 0;
                let ptr =
                    parameter_call!(self, avs_parameter_get_int_array, &mut length)?;
                let length = usize::try_from(length)
                    .map_err(|_| AvsError::with_str("array length overflow"))?;
                V::IntArray(unsafe { borrowed_slice(ptr, length) }?.to_vec())
            }
            T::FloatArray => {
                let mut length = 0;
                let ptr =
                    parameter_call!(self, avs_parameter_get_float_array, &mut length)?;
                let length = usize::try_from(length)
                    .map_err(|_| AvsError::with_str("array length overflow"))?;
                V::FloatArray(unsafe { borrowed_slice(ptr, length) }?.to_vec())
            }
            T::ColorArray => {
                let mut length = 0;
                let ptr =
                    parameter_call!(self, avs_parameter_get_color_array, &mut length)?;
                let length = usize::try_from(length)
                    .map_err(|_| AvsError::with_str("array length overflow"))?;
                V::ColorArray(
                    unsafe { borrowed_slice(ptr, length) }?
                        .iter()
                        .map(|&value| value.into())
                        .collect(),
                )
            }
        })
    }

    pub fn set_value(&mut self, value: AvsConfigValue) -> Result<(), AvsError> {
        let prepared = value.prepare(&self.parameter.r#type)?;
        let success = match self.parameter.r#type {
            AvsParameterType::Bool => {
                parameter_call!(self, avs_parameter_set_bool, prepared.value.b)?
            }
            AvsParameterType::Int | AvsParameterType::Select => {
                parameter_call!(self, avs_parameter_set_int, prepared.value.i)?
            }
            AvsParameterType::Float => {
                parameter_call!(self, avs_parameter_set_float, prepared.value.f)?
            }
            AvsParameterType::Color => {
                parameter_call!(self, avs_parameter_set_color, prepared.value.c)?
            }
            AvsParameterType::String | AvsParameterType::Resource => {
                parameter_call!(self, avs_parameter_set_string, prepared.value.s)?
            }
            _ => return Err(AvsError::with_str("parameter is read-only")),
        };
        self.check(success, "set_value")
    }
    pub fn set_bool(&mut self, value: bool) -> Result<(), AvsError> {
        self.set_value(AvsConfigValue::Bool(value))
    }
    pub fn set_int(&mut self, value: i64) -> Result<(), AvsError> {
        self.set_value(AvsConfigValue::Int(value))
    }
    pub fn set_select(&mut self, value: i64) -> Result<(), AvsError> {
        self.set_value(AvsConfigValue::Select(value))
    }
    pub fn set_float(&mut self, value: f64) -> Result<(), AvsError> {
        self.set_value(AvsConfigValue::Float(value))
    }
    pub fn set_color(&mut self, value: AvsColor) -> Result<(), AvsError> {
        self.set_value(AvsConfigValue::Color(value))
    }
    pub fn set_string(&mut self, value: impl Into<String>) -> Result<(), AvsError> {
        self.set_value(AvsConfigValue::String(value.into()))
    }
    pub fn set_resource(&mut self, value: impl Into<String>) -> Result<(), AvsError> {
        self.set_value(AvsConfigValue::Resource(value.into()))
    }
}

macro_rules! impl_try_into_value {
    ($type:ty; $($variant:ident),+ $(,)?) => {
        impl TryFrom<AvsConfigValue> for $type {
            type Error = AvsError;
            fn try_from(value: AvsConfigValue) -> Result<Self, Self::Error> {
                match value {
                    $(AvsConfigValue::$variant(value) => Ok(value),)+
                    _ => Err(AvsError::with_string(format!("parameter value is not {}", stringify!($type)))),
                }
            }
        }
    };
}
impl_try_into_value!(bool; Bool);
impl_try_into_value!(i64; Int, Select);
impl_try_into_value!(f64; Float);
impl_try_into_value!(AvsColor; Color);
impl_try_into_value!(String; String, Resource);
impl_try_into_value!(Vec<i64>; IntArray);
impl_try_into_value!(Vec<f64>; FloatArray);
impl_try_into_value!(Vec<AvsColor>; ColorArray);
